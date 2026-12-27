#ifndef GFX1993_CLIPPER_H
#define GFX1993_CLIPPER_H

#include "Pipeline.h"

#include <glm/glm.hpp>
#include <vector>

namespace gfx1993 {

class Clipper {
public:
  struct Plane {
    // Stores the plane as normal and *negative* distance so we cause a dot
    // product to calculate signed distance.
    glm::vec4 plane;

    // Creates a plane given by a normal and a distance to the origin along that
    // normal.
    Plane(const glm::vec3 &normal, float distance)
        : plane(normalize(normal), -distance) {}

    // Creates a plane from 3 given counter-clockwise points.
    Plane(const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c);

    inline bool inFrontSpace(const glm::vec3 &point) const {
      return distance(point) >= 0;
    }

    inline float distance(const glm::vec3 &point) const {
      return distance(glm::vec4(point, 1.f));
    }

    inline float distance(const glm::vec4 &pt) const { return dot(pt, plane); }

    inline glm::vec3 getNormal() const { return glm::vec3(plane); }
  };

  explicit Clipper(const Plane &plane);
  explicit Clipper(const std::vector<Plane> &planes);
  explicit Clipper();

  PointPrimitiveList clipPoints(const PointPrimitiveList &points) const;

  PointPrimitiveList clipPointsToNdc(const PointPrimitiveList &points) const;

  LinePrimitiveList clipLines(const LinePrimitiveList &lines) const;

  TrianglePrimitiveList clipTriangles(TrianglePrimitiveList triangles) const;

  // Clips the triangle (a, b, c) against all planes and appends what is left of
  // it to `out`: nothing if it is outside, the triangle itself if it is fully
  // inside, and one or more smaller triangles otherwise.
  void clipTriangleToNdc(const VertexOut &a, const VertexOut &b,
                         const VertexOut &c, TrianglePrimitiveList &out) const;

  // One bit for every plane that the clip-space position is outside of. A
  // triangle is fully outside if its corners share a bit, and fully inside if
  // none has any: clipTriangleToNdc() makes the same distinction.
  inline unsigned int outsidePlanes(const glm::vec4 &clipPosition) const {
    unsigned int mask = 0;
    for (size_t i = 0; i < planes.size(); ++i) {
      if (!(planes[i].distance(clipPosition) >= 0)) {
        mask |= 1u << i;
      }
    }
    return mask;
  }

  void toggleDebug() const { debugColorClips = !debugColorClips; }

private:
  std::vector<Plane> planes;

  // If set, colors created triangles in yellow;
  mutable bool debugColorClips = false;
  glm::vec4 debugClipColor = glm::vec4(1,0,1,1);
};

} // namespace gfx1993

#endif // GFX1993_CLIPPER_H
