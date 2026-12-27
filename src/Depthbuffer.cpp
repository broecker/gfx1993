#include "Depthbuffer.h"
#include "config.h"

#include <algorithm>
#include <cassert>
#include <iostream>

namespace gfx1993 {

Depthbuffer::Depthbuffer(unsigned int w, unsigned int h) : width(w), height(h),
  data(width*height) {
  depthWrites.resize(width*height);
}

void Depthbuffer::clear(float depth) {
  std::fill(data.begin(), data.end(), depth);
#if GFX1993_DEPTHBUFFER_LOG_WRITES
  std::fill(depthWrites.begin(), depthWrites.end(), 0);
#endif
}

void Depthbuffer::clear(float depth, const glm::ivec2 &first,
                        const glm::ivec2 &last) {
  for (int y = first.y; y <= last.y; ++y) {
    const size_t row = static_cast<size_t>(y) * width;
    std::fill(data.begin() + row + first.x, data.begin() + row + last.x + 1,
              depth);
#if GFX1993_DEPTHBUFFER_LOG_WRITES
    std::fill(depthWrites.begin() + row + first.x,
              depthWrites.begin() + row + last.x + 1, 0);
#endif
  }
}

bool Depthbuffer::conditionalPlot(const glm::vec3 &pos) {
  auto x = static_cast<int>(pos.x);
  auto y = static_cast<int>(pos.y);
  float z = pos.z;
  return conditionalPlot(x, y, z);
}

bool Depthbuffer::conditionalPlot(int x, int y, float z) {
  if (x < 0 || y < 0) {
    return false;
  }
  if (static_cast<unsigned int>(x) >= width ||
      static_cast<unsigned int>(y) >= height) {
    return false;
  }

  unsigned int i = x + width * y;
  if (data[i] > z) {
    data[i] = z;
#if GFX1993_DEPTHBUFFER_LOG_WRITES
    depthWrites[i]++;
#endif
    return true;
  } else
    return false;
}

}  // namespace gfx1993