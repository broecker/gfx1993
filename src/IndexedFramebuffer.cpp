#include "IndexedFramebuffer.h"

#include <algorithm>
#include <cstring>

namespace gfx1993 {

IndexedFramebuffer::IndexedFramebuffer(unsigned int w, unsigned int h)
    : width(w), height(h), data(static_cast<size_t>(w) * h) {
  for (size_t i = 0; i < palette.size(); ++i) {
    palette[i] = glm::u8vec4(i, i, i, 255);
  }
}

void IndexedFramebuffer::clear(uint8_t index) {
  std::fill(data.begin(), data.end(), index);
}

void IndexedFramebuffer::clear(uint8_t index, const glm::ivec2 &first,
                               const glm::ivec2 &last) {
  for (int y = first.y; y <= last.y; ++y) {
    const auto row = data.begin() + static_cast<size_t>(y) * width;
    std::fill(row + first.x, row + last.x + 1, index);
  }
}

void IndexedFramebuffer::fillUint8RgbaBuffer(uint8_t *buffer) const {
  static_assert(sizeof(glm::u8vec4) == 4, "four bytes, without padding");
  for (size_t i = 0; i < data.size(); ++i) {
    std::memcpy(buffer + 4 * i, &palette[data[i]], 4);
  }
}

std::vector<uint8_t> IndexedFramebuffer::getUint8RgbaBuffer() const {
  std::vector<uint8_t> result(data.size() * 4);
  fillUint8RgbaBuffer(result.data());
  return result;
}

} // namespace gfx1993
