#include <GUnit.h>

#include <algorithm>
#include <limits>
#include <random>
#include <vector>

#include <glm/ext.hpp>
#include <glm/gtc/epsilon.hpp>

#include "Clipper.h"

namespace gfx1993 {

using glm::epsilonEqual;
using glm::vec2;
using glm::vec3;
using glm::vec4;

// Deliberately not named `equal` -- unqualified `equal(vec, vec)` is
// ambiguous with (and, per partial ordering, loses to) glm::equal(vec, vec),
// which returns a component-wise vec<L,bool> instead of a bool. That
// silently turns EXPECT(equal(a, b)) into a no-op assertion that always
// reports success, since GUnit's EXPECT never gets a genuine bool.
//
// The epsilon also matters: std::numeric_limits<float>::min() (~1.175e-38,
// the smallest positive normal float) demands near-bit-exact equality --
// too tight for values produced by a chain of lerps/divisions, which
// routinely differ from a hand-computed expected value by ~1 ULP
// (~1.19e-7 at this scale).
constexpr float kTestEpsilon = 1e-4f;

template <class glm_type>
inline bool approxEqual(const glm_type &a, const glm_type &b) {
  return glm::all(epsilonEqual(a, b, kTestEpsilon));
}

// VertexOut is an aggregate with no default member initializers, so a plain
// `VertexOut v;` leaves worldPosition, worldNormal, color and every varying
// as indeterminate values. These helpers value-initialize with `{}` and then
// fill in what the test cares about, which keeps two things honest:
//
//  - TrianglePrimitive's constructor derives surfaceNormal from the *world*
//    positions, so a triangle built without them reads uninitialized memory
//    (gcc flags it as -Wuninitialized through glm's operator-). Setting
//    worldPosition alongside clipPosition is also what a real vertex shader
//    produces, and it makes surfaceNormal a genuine normal rather than the
//    NaN that normalize(cross(0, 0)) would yield.
//  - Clipping interpolates every varying when it splits an edge, so the
//    varying array has to start from a defined value too.
PointPrimitive makePoint(const vec3 &p) {
  VertexOut vout{};
  vout.clipPosition = vec4(p, 1);
  vout.worldPosition = p;
  return PointPrimitive(vout);
}

LinePrimitive makeLine(const vec3 &a, const vec3 &b) {
  VertexOut va{};
  va.clipPosition = vec4(a, 1);
  va.worldPosition = a;
  va.texcoord = vec2(0);

  VertexOut vb{};
  vb.clipPosition = vec4(b, 1);
  vb.worldPosition = b;
  vb.texcoord = vec2(1);

  return LinePrimitive(va, vb);
}

TrianglePrimitive makeTriangle(const vec3 &a, const vec3 &b, const vec3 &c) {
  VertexOut va{};
  va.clipPosition = vec4(a, 1);
  va.worldPosition = a;
  va.texcoord = vec2(0);

  VertexOut vb{};
  vb.clipPosition = vec4(b, 1);
  vb.worldPosition = b;
  vb.texcoord = vec2(1, 0);

  VertexOut vc{};
  vc.clipPosition = vec4(c, 1);
  vc.worldPosition = c;
  vc.texcoord = vec2(0, 1);

  return TrianglePrimitive(va, vb, vc);
}

GTEST("Clipper Plane Test"){SHOULD("Create from points"){
    Clipper::Plane plane(vec3(0, 0, 0), vec3(15, 0, 0), vec3(00, 20, 0));

// Plane lies on origin.
EXPECT(plane.distance(vec3(0, 0, 0)) == 0.f);
// With 0,0,1 as up, as we defined it on the yz plane
EXPECT(plane.getNormal() == vec3(0, 0, 1));
EXPECT(plane.inFrontSpace(vec3(0, 0, 1)));
} // namespace gfx1993

SHOULD("Calculate distances") {
  // Origin plane, with normal pointing up.
  Clipper::Plane plane(vec3(0, 1, 0), 0);

  // Points on plane.
  EXPECT(plane.distance(vec3(0, 0, 0)) == 0.f);
  EXPECT(plane.distance(vec3(2, 0, 5)) == 0.f);
  // Point one unit over plane.
  EXPECT(plane.distance(vec3(0, 1, 0)) == 1.f);
  // Point one unit below plane.
  EXPECT(plane.distance(vec3(0, -1, 0)) == -1.f);
}

SHOULD("Check coplanar frontspace") {
  // Origin plane, with normal pointing up.
  Clipper::Plane plane(vec3(0, 1, 0), 0);

  // Point on plane.
  EXPECT(plane.inFrontSpace(vec3(0, 0, 0)));
}

SHOULD("Check backspace") {
  // Origin plane, with normal pointing up.
  Clipper::Plane plane(vec3(0, 1, 0), 0);

  // Point 2 units below plane -- in back space.
  EXPECT(!plane.inFrontSpace(vec3(0, -2, 0)));
}

SHOULD("Check frontspace") {
  // Origin plane, with normal pointing up.
  Clipper::Plane plane(vec3(0, 1, 0), 0);

  // Point 2 units above plane along the normal -- in front space.
  EXPECT(plane.inFrontSpace(vec3(0, 2, 0)));
}

SHOULD("Create Ndc planes") {
  Clipper clipper;

  LinePrimitiveList lines;
  lines.push_back(makeLine(vec3(-2, 0, 0), vec3(2, 0, 0)));
  lines.push_back(makeLine(vec3(0, -2, 0), vec3(0, 2, 0)));
  lines.push_back(makeLine(vec3(0, 0, -2), vec3(0, 0, 2)));

  LinePrimitiveList clipped = clipper.clipLines(lines);

  ASSERT(clipped.size() == 3);
  EXPECT(approxEqual(clipped[0].a.clipPosition, vec4(-1, 0, 0, 1)));
  EXPECT(approxEqual(clipped[0].b.clipPosition, vec4(1, 0, 0, 1)));
  EXPECT(approxEqual(clipped[1].a.clipPosition, vec4(0, -1, 0, 1)));
  EXPECT(approxEqual(clipped[1].b.clipPosition, vec4(0, 1, 0, 1)));
  EXPECT(approxEqual(clipped[2].a.clipPosition, vec4(0, 0, -1, 1)));
  EXPECT(approxEqual(clipped[2].b.clipPosition, vec4(0, 0, 1, 1)));
}
}
;

GTEST("Clipper Point Test") {
  SHOULD("Clip points against single plane") {
    // Origin plane, with normal pointing up.
    Clipper clipper(Clipper::Plane(vec3(0, 1, 0), 0));

    PointPrimitiveList points;
    points.push_back(makePoint(vec3(0, 2, 0)));  // In front space.
    points.push_back(makePoint(vec3(0, -2, 0))); // In back space.

    PointPrimitiveList clipped = clipper.clipPoints(points);

    EXPECT(clipped.size() == 1);
    // Keep the front space point.
    EXPECT(approxEqual(clipped[0].p.clipPosition, vec4(0, 2, 0, 1)));
  }

  SHOULD("Clip points against single plane 2") {
    // XZ plane, normal pointing down at Y+2
    Clipper clipper(Clipper::Plane(vec3(0, -1, 0), -2));

    // Make 11 points that will cross the plane.
    PointPrimitiveList points;
    for (int i = 0; i <= 10; ++i) {
      points.push_back(makePoint(vec3(0, i, 0)));
    }

    PointPrimitiveList clipped = clipper.clipPoints(points);

    // Only the 3 points below the plane position of y = 2
    ASSERT(clipped.size() == 3);
    EXPECT(clipped[0].p.clipPosition.y == 0.f);
    EXPECT(clipped[1].p.clipPosition.y == 1.f);
    EXPECT(clipped[2].p.clipPosition.y == 2.f);
  }

  SHOULD("Clip points between two planes") {
    std::vector<Clipper::Plane> planes;
    // Bottom plane, at origin pointing up.
    planes.push_back(Clipper::Plane(vec3(0, 1, 0), 0));
    // Top plane, pointing down, 1 unit high.
    planes.push_back(Clipper::Plane(vec3(0, -1, 0), -1));
    Clipper clipper(planes);

    PointPrimitiveList points;
    points.push_back(makePoint(vec3(0, 0.5, 0))); // Inside
    points.push_back(makePoint(vec3(0, 2, 0)));   // Too high
    points.push_back(makePoint(vec3(0, -2, 0)));  // Too low
    points.push_back(makePoint(vec3(0, 0, 0)));   // Coplanar with bottom plane.

    PointPrimitiveList clipped = clipper.clipPoints(points);

    ASSERT(clipped.size() == 2);
    EXPECT(approxEqual(clipped[0].p.clipPosition, vec4(0, 0.5, 0, 1)));
    EXPECT(approxEqual(clipped[1].p.clipPosition, vec4(0, 0, 0, 1)));
  }
}
GTEST("Clipper Line Test") {
  SHOULD("Clip single line") {
    // Origin plane, with normal pointing up.
    Clipper clipper(Clipper::Plane(vec3(0, 1, 0), 0));

    LinePrimitiveList lines;
    lines.push_back(
        makeLine(vec3(0, 1, 0), vec3(0, -1, 0))); // Single line, top to bottom.
    lines.push_back(
        makeLine(vec3(0, -1, 0), vec3(0, 1, 0))); // Single bottom, to top.

    LinePrimitiveList clipped = clipper.clipLines(lines);

    ASSERT(clipped.size() == 2);

    EXPECT(clipped[0].a.clipPosition ==
           vec4(0, 1, 0, 1)); // First endpoint is unchanged.
    EXPECT(clipped[0].a.texcoord == vec2(0));
    EXPECT(clipped[0].b.clipPosition ==
           vec4(0, 0, 0, 1)); // Second endpoint got moved.
    EXPECT(clipped[0].b.texcoord ==
           vec2(0.5)); // Second parameters got interpolated.

    EXPECT(clipped[1].a.clipPosition ==
           vec4(0, 0, 0, 1)); // First endpoint moved to the plane.
    EXPECT(clipped[1].a.texcoord == vec2(0.5));
    EXPECT(clipped[1].b.clipPosition ==
           vec4(0, 1, 0, 1)); // Second endpoint is unchanged.
    EXPECT(clipped[1].b.texcoord == vec2(1));
  }

  SHOULD("Discard line in backspace") {
    // Origin plane, with normal pointing up.
    Clipper clipper(Clipper::Plane(vec3(0, 1, 0), 0));

    LinePrimitiveList lines;
    lines.push_back(makeLine(vec3(-2, -2, 0), vec3(5, -3, 2)));

    LinePrimitiveList clipped = clipper.clipLines(lines);

    EXPECT(clipped.empty());
  }

  SHOULD("Keep line in frontspace") {
    // Origin plane, with normal pointing up.
    Clipper clipper(Clipper::Plane(vec3(0, 1, 0), 0));

    LinePrimitiveList lines;
    lines.push_back(makeLine(vec3(-2, 1, 0), vec3(5, 0, 2)));

    LinePrimitiveList clipped = clipper.clipLines(lines);

    ASSERT(clipped.size() == 1);
    // Endpoints unchanged.
    EXPECT(clipped[0].a.clipPosition == vec4(-2, 1, 0, 1));
    EXPECT(clipped[0].a.texcoord == vec2(0));
    EXPECT(clipped[0].b.clipPosition == vec4(5, 0, 2, 1));
    EXPECT(clipped[0].b.texcoord == vec2(1));
  }

  SHOULD("Clip line against multiple planes") {
    std::vector<Clipper::Plane> planes;
    // Bottom XZ plane at Y-1; normal pointing up.
    planes.push_back(Clipper::Plane(vec3(0, 1, 0), -1));
    // Top XZ plane at Y+1; normal pointing down.
    planes.push_back(Clipper::Plane(vec3(0, -1, 0), -1));
    Clipper clipper(planes);

    LinePrimitiveList lines;
    lines.push_back(
        makeLine(vec3(0, 2, 0), vec3(0, -2, 0))); // Single line, top to bottom.
    lines.push_back(
        makeLine(vec3(0, -2, 0), vec3(0, 2, 0))); // Single bottom, to top.

    LinePrimitiveList clipped = clipper.clipLines(lines);

    ASSERT(clipped.size() == 2);
    EXPECT(approxEqual(clipped[0].a.texcoord, vec2(0.25)));
    EXPECT(approxEqual(clipped[0].b.clipPosition, vec4(0, -1, 0, 1)));
    EXPECT(approxEqual(clipped[0].b.texcoord, vec2(0.75)));

    EXPECT(approxEqual(clipped[1].a.clipPosition, vec4(0, -1, 0, 1)));
    EXPECT(approxEqual(clipped[1].a.texcoord, vec2(0.25)));
    EXPECT(approxEqual(clipped[1].b.clipPosition, vec4(0, 1, 0, 1)));
    EXPECT(approxEqual(clipped[1].b.texcoord, vec2(0.75)));
  }

  SHOULD("Clip line against multiple planes 2") {
    std::vector<Clipper::Plane> planes;
    // Bottom XZ plane at origin; normal pointing up.
    planes.push_back(Clipper::Plane(vec3(0, 1, 0), 0));
    // Right YZ plane at X+2; normal point at X-1
    planes.push_back(Clipper::Plane(vec3(-1, 0, 0), -2));
    Clipper clipper(planes);

    LinePrimitiveList lines;
    lines.push_back(makeLine(vec3(-2, -2, 0), vec3(4, 4, 0)));

    LinePrimitiveList clipped = clipper.clipLines(lines);

    ASSERT(clipped.size() == 1);
    EXPECT(approxEqual(clipped[0].a.clipPosition, vec4(0, 0, 0, 1)));
    EXPECT(approxEqual(clipped[0].b.clipPosition, vec4(2, 2, 0, 1)));
  }

  SHOULD("Clip line against coplanar planes") {
    // Origin plane, with normal pointing up.
    Clipper clipper(Clipper::Plane(vec3(0, 1, 0), 0));

    LinePrimitiveList lines;
    lines.push_back(makeLine(vec3(5, 0, 3), vec3(-5, 0, 2)));

    LinePrimitiveList clipped = clipper.clipLines(lines);

    ASSERT(clipped.size() == 1);
    // Both endpoints are unchanged.
    EXPECT(approxEqual(clipped[0].a.clipPosition, vec4(5, 0, 3, 1)));
    EXPECT(approxEqual(clipped[0].a.texcoord, vec2(0)));
    EXPECT(approxEqual(clipped[0].b.clipPosition, vec4(-5, 0, 2, 1)));
    EXPECT(approxEqual(clipped[0].b.texcoord, vec2(1)));
  }
}

GTEST("Clipper Triangle Test"){SHOULD("Not clip triangle in frontspace"){
    // YZ plane at origin with normal at +Y
    Clipper clipper(Clipper::Plane(vec3(0, 1, 0), 0));

TrianglePrimitiveList triangles;
triangles.push_back(makeTriangle(vec3(0, 3, 0), vec3(-2, 1, 0), vec3(2, 1, 0)));

TrianglePrimitiveList clipped = clipper.clipTriangles(triangles);

ASSERT(clipped.size() == 1);
EXPECT(approxEqual(clipped[0].a.clipPosition, vec4(0, 3, 0, 1)));
EXPECT(approxEqual(clipped[0].b.clipPosition, vec4(-2, 1, 0, 1)));
EXPECT(approxEqual(clipped[0].c.clipPosition, vec4(2, 1, 0, 1)));
}

SHOULD("Discard triangle in backspace") {
  // YZ plane at origin with normal at -Y
  Clipper clipper(Clipper::Plane(vec3(0, -1, 0), 0));

  TrianglePrimitiveList triangles;
  triangles.push_back(
      makeTriangle(vec3(0, 3, 0), vec3(-2, 1, 0), vec3(2, 1, 0)));

  TrianglePrimitiveList clipped = clipper.clipTriangles(triangles);

  EXPECT(clipped.empty());
}

SHOULD("Not clip triangle against coplanar plane") {
  // XY plane with normal at +Z
  Clipper clipper(Clipper::Plane(vec3(0, 0, 1), 0));

  TrianglePrimitiveList triangles;
  // Triangle on XY plane.
  triangles.push_back(
      makeTriangle(vec3(0, 3, 0), vec3(-2, 1, 0), vec3(2, 1, 0)));

  TrianglePrimitiveList clipped = clipper.clipTriangles(triangles);

  ASSERT(clipped.size() == 1);
  EXPECT(approxEqual(clipped[0].a.clipPosition, vec4(0, 3, 0, 1)));
  EXPECT(approxEqual(clipped[0].b.clipPosition, vec4(-2, 1, 0, 1)));
  EXPECT(approxEqual(clipped[0].c.clipPosition, vec4(2, 1, 0, 1)));
}

SHOULD("Clip triangle with a single point inside") {
  // XZ plane at two units over the origin.
  Clipper clipper(Clipper::Plane(vec3(0, 1, 0), 2));

  TrianglePrimitiveList triangles;
  // Triangle on XY plane.
  triangles.push_back(
      makeTriangle(vec3(0, 4, 0), vec3(-4, 0, 0), vec3(4, 0, 0)));

  TrianglePrimitiveList clipped = clipper.clipTriangles(triangles);

  ASSERT(clipped.size() == 1);
  EXPECT(approxEqual(clipped[0].a.clipPosition,
                     vec4(0, 4, 0, 1))); // Top vertex is unchanged.
  EXPECT(approxEqual(clipped[0].b.clipPosition,
                     vec4(-2, 2, 0, 1))); // Bottom left got moved.
  EXPECT(approxEqual(clipped[0].c.clipPosition,
                     vec4(2, 2, 0, 1))); // Bottom right got moved.
}

SHOULD("Clip triangle with a single point inside 2") {

  Clipper clipper(Clipper::Plane(vec3(-1, 0, 0), 2));

  TrianglePrimitiveList triangles;
  triangles.push_back(
      makeTriangle(vec3(0, 4, 0), vec3(-4, 0, 0), vec3(4, 0, 0)));

  TrianglePrimitiveList clipped = clipper.clipTriangles(triangles);

  ASSERT(clipped.size() == 1);
  EXPECT(approxEqual(clipped[0].a.clipPosition,
                     vec4(-2, 2, 0, 1))); // Top vertex got moved.
  EXPECT(approxEqual(clipped[0].b.clipPosition,
                     vec4(-4, 0, 0, 1))); // Bottom left is unchanged.
  EXPECT(approxEqual(clipped[0].c.clipPosition,
                     vec4(-2, 0, 0, 1))); // Bottom right got moved.
}

SHOULD("Clip triangle with a single point inside 3") {

  Clipper clipper(Clipper::Plane(vec3(1, 0, 0), 2));

  TrianglePrimitiveList triangles;
  triangles.push_back(
      makeTriangle(vec3(0, 4, 0), vec3(-4, 0, 0), vec3(4, 0, 0)));

  TrianglePrimitiveList clipped = clipper.clipTriangles(triangles);

  ASSERT(clipped.size() == 1);
  EXPECT(approxEqual(clipped[0].a.clipPosition,
                     vec4(2, 2, 0, 1))); // Top vertex got moved.
  EXPECT(approxEqual(clipped[0].b.clipPosition,
                     vec4(2, 0, 0, 1))); // Bottom left got moved.
  EXPECT(approxEqual(clipped[0].c.clipPosition,
                     vec4(4, 0, 0, 1))); // Bottom right is unchanged.
}

SHOULD("Clip triangle with two points inside") {
  Clipper clipper(Clipper::Plane(vec3(0, -1, 0), 0));

  TrianglePrimitiveList triangles;
  triangles.push_back(
      makeTriangle(vec3(0, 1, 0), vec3(-2, -1, 0), vec3(2, 1, 0)));

  auto clipped = clipper.clipTriangles(triangles);

  ASSERT(clipped.size() == 1);
  // Top position, newly interpolated at the midpoint of the a-b edge.
  EXPECT(approxEqual(clipped[0].a.clipPosition, vec4(-1, 0, 0, 1)));
  // Bottom left unchanged.
  EXPECT(approxEqual(clipped[0].b.clipPosition, vec4(-2, -1, 0, 1)));
  // Right position newly interpolated, at the midpoint of the c-b edge.
  EXPECT(approxEqual(clipped[0].c.clipPosition, vec4(0, 0, 0, 1)));
}

SHOULD("Clip triangle against vertical plane") {
  auto planes = std::vector<Clipper::Plane>{Clipper::Plane(vec3(1, 0, 0), 0)};

  auto triangles = TrianglePrimitiveList{
      makeTriangle(vec3(0, 2, 0), vec3(-4, -2, 0), vec3(4, -2, 0))};

  Clipper clipper(planes);

  auto clipped = clipper.clipTriangles(triangles);

  // Do not create new triangles.
  ASSERT(clipped.size() == 1);

  // Keep the 'right' triangle.
  EXPECT(approxEqual(clipped[0].a.clipPosition, vec4(0, 2, 0, 1)));
  EXPECT(approxEqual(clipped[0].b.clipPosition, vec4(0, -2, 0, 1)));
  EXPECT(approxEqual(clipped[0].c.clipPosition, vec4(4, -2, 0, 1)));
}

SHOULD("Clip triangle against vertical plane 2") {
  auto planes = std::vector<Clipper::Plane>{Clipper::Plane(vec3(-1, 0, 0), 0)};

  auto triangles = TrianglePrimitiveList{
      makeTriangle(vec3(0, 2, 0), vec3(-4, -2, 0), vec3(4, -2, 0))};

  Clipper clipper(planes);

  auto clipped = clipper.clipTriangles(triangles);

  // Do not create new triangles.
  ASSERT(clipped.size() == 1);

  // Keep the 'left' triangle.
  EXPECT(approxEqual(clipped[0].a.clipPosition, vec4(0, 2, 0, 1)));
  EXPECT(approxEqual(clipped[0].b.clipPosition, vec4(-4, -2, 0, 1)));
  EXPECT(approxEqual(clipped[0].c.clipPosition, vec4(0, -2, 0, 1)));
}

SHOULD("Clip triangle against multiple planes") {
  auto planes = std::vector<Clipper::Plane>{
      Clipper::Plane(vec3(0, 1, 0), 0), Clipper::Plane(vec3(1, 0, 0), 0),
      Clipper::Plane(vec3(-1, 0, 0),
                     -5) // This one should not interact with the triangle.
  };
  Clipper clipper(planes);

  TrianglePrimitiveList triangles{
      makeTriangle(vec3(0, 2, 0), vec3(-4, -2, 0), vec3(4, -2, 0))};

  auto clipped = clipper.clipTriangles(triangles);

  // Triangle is clipped by the vertical and horizontal planes.
  ASSERT(clipped.size() == 1);
  EXPECT(approxEqual(clipped[0].a.clipPosition, vec4(0, 2, 0, 1)));
  EXPECT(approxEqual(clipped[0].b.clipPosition, vec4(0, 0, 0, 1)));
  EXPECT(approxEqual(clipped[0].c.clipPosition, vec4(2, 0, 0, 1)));
}

SHOULD("Discard triangle if behind w=0 plane") {
  TrianglePrimitiveList triangle{TrianglePrimitive{
      VertexOut{.clipPosition = vec4(0, 2, 0, -1)},
      VertexOut{.clipPosition = vec4(-2, 0, 0, -1)},
      VertexOut{.clipPosition = vec4(2, 2, 0, -1)},
  }};

  Clipper clipper;

  auto clipped = clipper.clipTriangles(triangle);

  EXPECT(clipped.empty());
}

SHOULD("Clip single triangles to NDC") {
  const Clipper clipper;
  const auto clip = [&](const vec3 &a, const vec3 &b, const vec3 &c) {
    TrianglePrimitiveList out;
    clipper.clipTriangleToNdc(VertexOut{.clipPosition = vec4(a, 1)},
                              VertexOut{.clipPosition = vec4(b, 1)},
                              VertexOut{.clipPosition = vec4(c, 1)}, out);
    return out;
  };

  // Fully inside: kept as it is.
  const auto inside = clip(vec3(0), vec3(0.5, 0, 0), vec3(0, 0.5, 0));
  ASSERT(inside.size() == 1);
  EXPECT(inside[0].a.clipPosition == vec4(0, 0, 0, 1));
  EXPECT(inside[0].b.clipPosition == vec4(0.5, 0, 0, 1));
  EXPECT(inside[0].c.clipPosition == vec4(0, 0.5, 0, 1));

  // Fully outside a single plane.
  EXPECT(clip(vec3(2, 0, 0), vec3(3, 0, 0), vec3(2, 1, 0)).empty());

  // Outside, but not all vertices are outside of the same plane.
  EXPECT(clip(vec3(2.5, 0, 0), vec3(0, 2.5, 0), vec3(3, 3, 0)).empty());

  // Cut by the right plane into a quad, i.e. two triangles.
  const auto cut = clip(vec3(0, -0.5, 0), vec3(2, 0, 0), vec3(0, 0.5, 0));
  ASSERT(cut.size() == 2);
  for (const auto &t : cut) {
    for (const VertexOut *v : {&t.a, &t.b, &t.c}) {
      EXPECT(v->clipPosition.x <= 1.f);
    }
  }
}

SHOULD("Clip a shared edge to the same points in both triangles") {
  // The edge pq goes from p to q in one triangle and from q to p in the other.
  // Where it leaves the view, both have to end in exactly the same place.
  const Clipper clipper;
  std::mt19937 rng(1993);
  std::uniform_real_distribution<float> unit(-1.f, 1.f);
  // The points on the right plane that belong to the edge. Only p and q are
  // green, so everything else there is darker.
  const auto pointsOnEdge = [&](const VertexOut &a, const VertexOut &b,
                                const VertexOut &c) {
    TrianglePrimitiveList out;
    clipper.clipTriangleToNdc(a, b, c, out);
    std::vector<vec4> points;
    for (const auto &t : out) {
      for (const VertexOut *v : {&t.a, &t.b, &t.c}) {
        if (v->color.g > 0.99f &&
            v->clipPosition.x > 0.9f * v->clipPosition.w &&
            std::find(points.begin(), points.end(), v->clipPosition) ==
                points.end()) {
          points.push_back(v->clipPosition);
        }
      }
    }
    return points;
  };
  int different = 0;
  for (int i = 0; i < 1000; ++i) {
    const auto vertex = [&](float x, float y, float green) {
      VertexOut v{};
      const float w = 2.f + unit(rng);
      v.clipPosition = vec4(x * w, y * w, unit(rng) * w * 0.5f, w);
      v.color = vec4(0, green, 0, 1);
      return v;
    };
    const VertexOut p = vertex(unit(rng) * 0.5f, unit(rng) * 0.3f, 1),
                    q = vertex(2.f + unit(rng) * 0.5f, unit(rng) * 0.3f, 1),
                    above = vertex(unit(rng) * 0.5f, 0.8f, 0),
                    below = vertex(unit(rng) * 0.5f, -0.8f, 0);
    const auto one = pointsOnEdge(p, q, above),
               other = pointsOnEdge(q, p, below);
    ASSERT(one.size() == 1);
    ASSERT(other.size() == 1);
    different += one[0] != other[0];
  }
  EXPECT(different == 0);
}

SHOULD("Tell which planes a position is outside of") {
  const Clipper clipper;
  const auto outside = [&](const vec3 &p) {
    return clipper.outsidePlanes(vec4(p, 1));
  };
  EXPECT(outside(vec3(0)) == 0u);
  const unsigned int right = outside(vec3(2, 0, 0)),
                     above = outside(vec3(0, 2, 0));
  EXPECT(right != 0u);
  EXPECT(above != 0u);
  EXPECT((right & above) == 0u);
  EXPECT(outside(vec3(2, 2, 0)) == (right | above));
}
}
;

} // namespace gfx1993
