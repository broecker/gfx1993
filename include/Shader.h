#ifndef SHADER_INCLUDED
#define SHADER_INCLUDED

#include <memory>

#include "Pipeline.h"
#include "Texture.h"

namespace gfx1993 {

// Base class for vertex transformations. This is called on all given vertices
// for a draw operation.
class VertexShader {
public:
  virtual ~VertexShader() = default;

  // Called once per draw, on the calling thread, before any transformSingle().
  // Compute anything here that is the same for all vertices.
  virtual void beginDraw() {}

  // A copy of this shader as it is now, for a rasterizer that runs the shader
  // after the draw call has returned (queued mode). Null (the default): there
  // is none, and the vertices are transformed during the call. A subclass has
  // to override this again: a copy of another type than the shader's own isn't
  // used.
  virtual std::shared_ptr<VertexShader> snapshot() const { return nullptr; }

  // May be called from several threads at once.
  virtual VertexOut transformSingle(const Vertex &in) = 0;

  // for STL algorithms
  VertexOut operator()(const Vertex &in) { return transformSingle(in); }
};

// Simulates the OpenGL fixed function pipeline. It transforms vertices using a
// model, view and projection matrix.
class DefaultVertexTransform : public VertexShader {
public:
  glm::mat4 modelMatrix;
  glm::mat4 viewMatrix;
  glm::mat4 projectionMatrix;

  // Combines the matrices. Subclasses that override this must call it too, and
  // code that calls transformSingle() itself must call this after changing a
  // matrix.
  void beginDraw() override;

  std::shared_ptr<VertexShader> snapshot() const override {
    return std::make_shared<DefaultVertexTransform>(*this);
  }

  VertexOut transformSingle(const Vertex &in) override;

private:
  glm::mat4 modelViewProjectionMatrix = glm::mat4(1.f);
};

// Base class for shading fragments. This shader is called once the fragment
// actually passes the depth test.
class FragmentShader {
public:
  virtual ~FragmentShader() = default;

  // May be called from several threads at once.
  virtual Fragment shadeSingle(const ShadingGeometry &in) = 0;

  // Shades a row of a triangle's pixels: writes span.size fragments to `out`.
  // By default it calls shadeSingle() for each. Overriding it is faster,
  // because only what it reads is interpolated, and there is one virtual call
  // instead of one per pixel. It must give the same colors as shadeSingle(),
  // which still shades points, lines and the screen-filling quad.
  // May be called from several threads at once.
  virtual void shadeSpan(const ShadingSpan &span, Fragment *out);

  // As VertexShader::snapshot(). Null (the default): draws with this shader
  // can't be queued, and are drawn during the call.
  virtual std::shared_ptr<FragmentShader> snapshot() const { return nullptr; }
};

// Base class for shading in 256 colors, for an IndexedFramebuffer. Like
// FragmentShader, it is called for pixels that passed the depth test.
class IndexShader {
public:
  virtual ~IndexShader() = default;

  // Shades a row of span.size pixels. Points and lines have only one.
  // `pixels` is the picture itself, so a pixel can be read before it is written
  // (to look up a mix of both colors, or to XOR them), and one that isn't
  // written stays as it was. Set `holes[i]` (they are false before) for those:
  // then no depth is written there, either.
  // May be called from several threads at once.
  virtual void shadeSpan(const ShadingSpan &span, uint8_t *pixels,
                         bool *holes) = 0;

  // As VertexShader::snapshot(). Null (the default): draws with this shader
  // can't be queued, and are drawn during the call.
  virtual std::shared_ptr<IndexShader> snapshot() const { return nullptr; }
};

// Shades everything with one palette index.
class SingleIndexShader : public IndexShader {
public:
  explicit SingleIndexShader(uint8_t index) : index(index) {}

  void shadeSpan(const ShadingSpan &span, uint8_t *pixels,
                 bool *holes) override;

  std::shared_ptr<IndexShader> snapshot() const override {
    return std::make_shared<SingleIndexShader>(*this);
  }

  uint8_t index;
};

// Shades all fragments as the geometry's unlit color vertex attribute.
class InputColorShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) override;
  void shadeSpan(const ShadingSpan &span, Fragment *out) override;

  std::shared_ptr<FragmentShader> snapshot() const override {
    return std::make_shared<InputColorShader>(*this);
  }
};

// Shades all fragments as the underlying normal in world coordinates.
class NormalColorShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) override;
  void shadeSpan(const ShadingSpan &span, Fragment *out) override;

  std::shared_ptr<FragmentShader> snapshot() const override {
    return std::make_shared<NormalColorShader>(*this);
  }
};

// Shades all fragments in a single, constant color.
class SingleColorShader : public FragmentShader {
public:
  SingleColorShader(const glm::vec4 initialColor) : color(initialColor) {}

  Fragment shadeSingle(const ShadingGeometry &in) override;
  void shadeSpan(const ShadingSpan &span, Fragment *out) override;

  std::shared_ptr<FragmentShader> snapshot() const override {
    return std::make_shared<SingleColorShader>(*this);
  }

  inline void setColor(const glm::vec4 &color) { this->color = color; }

private:
  glm::vec4 color;
};

class TextureShader : public FragmentShader {
public:
  TextureShader(std::shared_ptr<Texture> texture) : mode(Texture::LookupMode::CLAMP), texture(texture) {}

  Fragment shadeSingle(const ShadingGeometry &in) override;
  void shadeSpan(const ShadingSpan &span, Fragment *out) override;

  std::shared_ptr<FragmentShader> snapshot() const override {
    return std::make_shared<TextureShader>(*this);
  }

  inline void setTexture(std::shared_ptr<Texture> tex) {
    texture = tex;
  }

  Texture::LookupMode       mode;

protected:
  std::shared_ptr<Texture>  texture;
};

// Visualizes u/v (i.e. texture) coordinates.
class UVShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) override {
    return Fragment{glm::vec4(in.texcoord, 0.f, 1.f)};
  }

  std::shared_ptr<FragmentShader> snapshot() const override {
    return std::make_shared<UVShader>(*this);
  }
};

class SkyboxVertexShader : public VertexShader {
public:
  VertexOut transformSingle(const Vertex &in) override;

  std::shared_ptr<VertexShader> snapshot() const override {
    return std::make_shared<SkyboxVertexShader>(*this);
  }

  // This needs to be updated after every camera update.
  glm::mat4 inverseViewProjection;
};

class SkyboxFragmentShader : public FragmentShader {
public:
  SkyboxFragmentShader(const glm::vec3& sky,
                       const glm::vec3& horizon,
                       const glm::vec3& ground) : sky(sky), horizon(horizon), ground(ground) {}

  Fragment shadeSingle(const ShadingGeometry& in) override;

  std::shared_ptr<FragmentShader> snapshot() const override {
    return std::make_shared<SkyboxFragmentShader>(*this);
  }

private:
  glm::vec3 sky, horizon, ground;
};

} // namespace gfx1993
#endif