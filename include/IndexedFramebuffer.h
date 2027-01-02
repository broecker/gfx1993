#ifndef GFX1993_INDEXEDFRAMEBUFFER_H
#define GFX1993_INDEXEDFRAMEBUFFER_H

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

namespace gfx1993 {

// A picture in 256 colors, as on a VGA card: a byte per pixel, which is an
// index into a palette. An IndexShader draws to it. The palette is only looked
// at when the picture is shown, so changing it (to fade, or to let water flow)
// changes the pixels that are already there.
class IndexedFramebuffer {
public:
  using Palette = std::array<glm::u8vec4, 256>; // RGBA

  // All pixels are 0, and the palette is a ramp from black to white.
  IndexedFramebuffer(unsigned int w, unsigned int h);

  Palette palette;

  void clear(uint8_t index);
  // Only the rectangle between two pixels inside the buffer, both included.
  void clear(uint8_t index, const glm::ivec2 &first, const glm::ivec2 &last);

  unsigned int getWidth() const { return width; }
  unsigned int getHeight() const { return height; }

  // The pixels, row by row from the top.
  uint8_t *getPixels() { return data.data(); }
  const uint8_t *getPixels() const { return data.data(); }

  uint8_t *getPixels(const glm::ivec2 &p) {
    assert(static_cast<unsigned int>(p.x) < width);
    assert(static_cast<unsigned int>(p.y) < height);
    return &data[p.x + static_cast<size_t>(p.y) * width];
  }

  uint8_t getPixel(const glm::ivec2 &p) const {
    assert(static_cast<unsigned int>(p.x) < width);
    assert(static_cast<unsigned int>(p.y) < height);
    return data[p.x + static_cast<size_t>(p.y) * width];
  }

  // The picture in the colors of the palette, width * height * 4 bytes.
  void fillUint8RgbaBuffer(uint8_t *buffer) const;
  std::vector<uint8_t> getUint8RgbaBuffer() const;

private:
  unsigned int width, height;
  std::vector<uint8_t> data;
};

} // namespace gfx1993

#endif // GFX1993_INDEXEDFRAMEBUFFER_H
