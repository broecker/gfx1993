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
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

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

// What a lookup returns for a stored texel: the texel itself, or for 8-bit
// colours a vec4 from 0 to 1.
template<typename Stored>
struct TexelTraits {
  using Texel = Stored;
  static Texel load(const Stored& s) { return s; }
};

template<>
struct TexelTraits<glm::u8vec4> {
  using Texel = glm::vec4;
  static Texel load(const glm::u8vec4& s) { return glm::vec4(s) / 255.f; }
  // Clamps to the range from 0 to 1.
  static glm::u8vec4 store(const Texel& t) {
    return glm::u8vec4(glm::clamp(t, 0.f, 1.f) * 255.f + 0.5f);
  }
};

// A grid of texels, which are kept as `Stored`. Lookups return a `Texel`.
template<typename Stored>
class TextureInterface {
public:
  using Traits = TexelTraits<Stored>;
  using Texel = typename Traits::Texel;

  virtual ~TextureInterface() = default;

  // `texels` may point into `data`.
  TextureInterface(const TextureInterface&) = delete;
  TextureInterface& operator=(const TextureInterface&) = delete;

  const std::string& getId() const { return id; }

  using LookupMode = TextureLookup;
  static constexpr LookupMode CLAMP = LookupMode::CLAMP;
  static constexpr LookupMode REPEAT = LookupMode::REPEAT;

  // Returns a texel in the uv coordinate range [0..1]
  Texel getTexel(const glm::vec2& texCoords, LookupMode mode=CLAMP) const {
    return getTexel(texelAt(texCoords, width, height, mode));
  }

  // Returns a texel im the image coordinate range [0..width/height)
  Texel getTexel(const glm::ivec2& imgCoords, LookupMode mode=CLAMP) const {
    return getTexel(texelAt(imgCoords, width, height, mode));
  }

  unsigned int getWidth() const { return width; }
  unsigned int getHeight() const { return height; }

protected:
  // Owns its texels.
  TextureInterface(unsigned int w, unsigned int h, const std::string& id) :
    id(id), width(w), height(h), data(size_t(w)*h, Stored()), texels(data.data()) {}

  // Reads the caller's texels in place.
  TextureInterface(unsigned int w, unsigned int h, const std::string& id,
                   std::shared_ptr<const Stored> texels) :
    id(id), width(w), height(h), shared(std::move(texels)), texels(shared.get()) {}

  // Only for a texture that owns its texels.
  void setTexel(unsigned int x, unsigned int y, const Stored& c) {
    assert(x < width);
    assert(y < height);
    assert(!data.empty());
    data[x + size_t(y) * width] = c;
  }

private:
  Texel getTexel(const glm::uvec2& at) const {
    assert(at.x < width);
    assert(at.y < height);
    return Traits::load(texels[at.x + size_t(at.y) * width]);
  }

  std::string                    id;
  unsigned int                   width, height;
  std::vector<Stored>            data;   // empty if the texels are shared
  std::shared_ptr<const Stored>  shared; // null if they are not
  const Stored*                  texels;
};

// A texture with 8 bits for each of red, green, blue and alpha. Colours are
// from 0 to 1 on the outside; what is made from colours is clamped to that and
// rounded to 8 bits.
class Texture : public TextureInterface<glm::u8vec4> {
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

  // Reads the pixels where they are instead of copying them: whoever shares
  // them may change them, but not while something is drawn. `rgba` holds
  // width * height * 4 bytes, the row at v = 0 first. Returns nullptr without
  // pixels.
  static std::unique_ptr<Texture> fromBytes(unsigned int width, unsigned int height,
                                            std::shared_ptr<const uint8_t> rgba);

  static std::unique_ptr<Texture> perlinNoise(unsigned int width, 
                                              unsigned int height,
                                              const glm::vec2& scale = glm::vec2(1));

private:
  using TextureInterface::TextureInterface;

  void setColor(unsigned int x, unsigned int y, const glm::vec4& color) {
    setTexel(x, y, Traits::store(color));
  }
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
