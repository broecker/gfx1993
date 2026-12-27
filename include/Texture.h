//
// Created by mbroecker on 4/19/20.
//
#ifndef GFX1993_TEXTURE_H
#define GFX1993_TEXTURE_H

#include <cassert>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace gfx1993 {

enum class TextureLookup {
  CLAMP,
  REPEAT,
};

// The texel at a uv coordinate in the range [0..1] of a texture of this size.
inline glm::uvec2 texelAt(const glm::vec2& texCoords, unsigned int width, unsigned int height,
                          TextureLookup mode) {
  const glm::vec2 uv = mode == TextureLookup::REPEAT
                           ? texCoords - glm::floor(texCoords)
                           : glm::clamp(texCoords, glm::vec2(0), glm::vec2(1));

  // The coordinates are offset by 0.5 to lie in the /center/ of each texel. See
  // Van Verth, Bishop: Essential Mathematics for Games, 2nd Ed, pg 311 
  const glm::vec2 tx = uv * glm::vec2(width-1, height-1) - glm::vec2(0.5);
  return glm::uvec2(ceil(tx.x), ceil(tx.y));
}

// The texel at an image coordinate, brought into the range [0..width/height).
inline glm::uvec2 texelAt(const glm::ivec2& imgCoords, unsigned int width, unsigned int height,
                          TextureLookup mode) {
  return glm::uvec2(mode == TextureLookup::REPEAT
                        ? glm::abs(imgCoords) % glm::ivec2(width, height)
                        : glm::clamp(imgCoords, glm::ivec2(0), glm::ivec2(width-1, height-1)));
}

template<typename TexelType>
class TextureInterface {
public:
  TextureInterface(unsigned int w, unsigned int h, const std::string& id) : 
    id(id), width(w), height(h), data(w*h, TexelType()) {}

  virtual ~TextureInterface() = default;

  const std::string& getId() const { return id; }

  using LookupMode = TextureLookup;
  static constexpr LookupMode CLAMP = LookupMode::CLAMP;
  static constexpr LookupMode REPEAT = LookupMode::REPEAT;

  // Returns a texel in the uv coordinate range [0..1]
  const TexelType& getTexel(const glm::vec2& texCoords, LookupMode mode=CLAMP) const {
    const glm::uvec2 at = texelAt(texCoords, width, height, mode);
    return getTexel(at.x, at.y);
  }

  // Returns a texel im the image coordinate range [0..width/height)
  const TexelType& getTexel(const glm::ivec2& imgCoords, LookupMode mode=CLAMP) const {
    const glm::uvec2 at = texelAt(imgCoords, width, height, mode);
    return getTexel(at.x, at.y);
  }

  unsigned int getWidth() const { return width; }
  unsigned int getHeight() const { return height; }

protected:
  std::string               id;
  unsigned int              width, height;
  std::vector<TexelType>    data;

  inline void setTexel(unsigned int x, unsigned int y, const TexelType& c) {
    assert(x < width);
    assert(y < height);
    data[x + y * width] = c;
  }

  inline const TexelType& getTexel(unsigned int x, unsigned int y) const {
    assert(x < width);
    assert(y < height);
    return data[x + y*width];
  }
};

class Texture : public TextureInterface<glm::vec4> {
public:
  static std::unique_ptr<Texture> makeFlat(unsigned int width, unsigned int height,
                                           const glm::vec4 &fillColor);

  static std::unique_ptr<Texture> makeCheckerboard(unsigned int width,
                                                   unsigned int height,
                                                   unsigned int checkerSize,
                                                   const glm::vec4 &a,
                                                   const glm::vec4 &b);

  static std::unique_ptr<Texture> loadPPM(const std::string &filename);

  static std::unique_ptr<Texture> fromVec4s(unsigned int width, 
                                            unsigned int height,
                                            const std::vector<glm::vec4>& data);

  static std::unique_ptr<Texture> perlinNoise(unsigned int width, 
                                              unsigned int height,
                                              const glm::vec2& scale = glm::vec2(1));

private:
  Texture(unsigned int width, unsigned int height, const std::string& id) : 
    TextureInterface<glm::vec4>(width, height, id) {}
};

// A texture with 8 bits for each of red, green, blue and alpha, a quarter of
// Texture's memory. Texels come out as Texture's do, from 0 to 1. It reads the
// pixels where they are instead of copying them: whoever shares them may change
// them, but not while something is drawn.
class Texture8 {
public:
  using LookupMode = TextureLookup;
  static constexpr LookupMode CLAMP = LookupMode::CLAMP;
  static constexpr LookupMode REPEAT = LookupMode::REPEAT;

  // `rgba` holds width * height * 4 bytes, the row at v = 0 first. Returns
  // nullptr without pixels.
  static std::unique_ptr<Texture8> fromBytes(unsigned int width, unsigned int height,
                                             std::shared_ptr<const uint8_t> rgba);

  // As TextureInterface's.
  glm::vec4 getTexel(const glm::vec2& texCoords, LookupMode mode=CLAMP) const {
    return getTexel(texelAt(texCoords, width, height, mode));
  }
  glm::vec4 getTexel(const glm::ivec2& imgCoords, LookupMode mode=CLAMP) const {
    return getTexel(texelAt(imgCoords, width, height, mode));
  }

  unsigned int getWidth() const { return width; }
  unsigned int getHeight() const { return height; }

private:
  Texture8(unsigned int width, unsigned int height, std::shared_ptr<const uint8_t> rgba) :
    width(width), height(height), rgba(std::move(rgba)) {}

  glm::vec4 getTexel(const glm::uvec2& at) const {
    assert(at.x < width);
    assert(at.y < height);
    const uint8_t* t = rgba.get() + 4 * (at.x + size_t(at.y) * width);
    return glm::vec4(t[0], t[1], t[2], t[3]) / 255.f;
  }

  unsigned int                    width, height;
  std::shared_ptr<const uint8_t>  rgba;
};

class HeightMap : public TextureInterface<float> {
public:
  static std::unique_ptr<HeightMap> makeFlat(unsigned int x, unsigned int z);

  static std::unique_ptr<HeightMap> perlinNoise(
    unsigned int width, unsigned int height,
    const glm::vec3& scale = glm::vec3(1),
    const glm::vec3& offset = glm::vec3(0));

  void setHeight(unsigned int x, unsigned int z, float height) {
    setTexel(x, z, height);
    maxHeight = glm::max(maxHeight, height);
    minHeight = glm::min(minHeight, height);
  }

  float getMinHeight() const { return minHeight; }
  float getMaxHeight() const { return maxHeight; }

private:
  HeightMap(unsigned int width, unsigned int height, const std::string& id) : 
    TextureInterface<float>(width, height, id),
    minHeight(std::numeric_limits<float>::max()),
    maxHeight(std::numeric_limits<float>::min()) {}

  float minHeight, maxHeight;
};

} // namespace gfx1993

#endif // GFX1993_TEXTURE_H
