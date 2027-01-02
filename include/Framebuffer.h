#ifndef FRAMEBUFFER_INCLUDED
#define FRAMEBUFFER_INCLUDED

#include <cassert>
#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace gfx1993 {

class Framebuffer {
public:
  Framebuffer(unsigned int w, unsigned int h);
  Framebuffer(const Framebuffer &cp) = default;

  virtual ~Framebuffer() = default;

  virtual void clear(const glm::vec4 &c);
  // Only the rectangle between two pixels inside the buffer, both included.
  void clear(const glm::vec4 &c, const glm::ivec2 &first,
             const glm::ivec2 &last);

  inline void plot(const glm::ivec2 &p, const glm::vec4 &c) {
    this->plot(p.x, p.y, c);
  }

  // Inline, because this runs for every fragment.
  inline void plot(unsigned int x, unsigned int y, const glm::vec4 &c) {
    if (x < width && y < height) {
      data[x + y * width] = c;
    }
  }

  inline unsigned int getWidth() const { return width; }

  inline unsigned int getHeight() const { return height; }

  inline const glm::vec4 &getPixel(const glm::ivec2 &p) const {
    return getPixel(p.x, p.y);
  }

  inline const glm::vec4 &getPixel(unsigned int x, unsigned int y) const {
    assert(x <= (width-1));
    assert(y <= (height-1));
    return data[x + y * width];
  }

  // Nearest-lookup, based on relative coordinates.
  const glm::vec4& getPixel(const glm::vec2& p) const;

  inline const glm::vec4 *getPixels() const { return &data[0]; }

  void fillUint8RgbaBuffer(uint8_t* buffer) const;
  std::vector<uint8_t> getUint8RgbaBuffer() const;


protected:
  unsigned int width, height;
  std::vector<glm::vec4> data;
};

} // namespace gfx1993

#endif