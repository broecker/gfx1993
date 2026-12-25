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

  VertexOut transformSingle(const Vertex &in) override;

private:
  glm::mat4 modelViewProjectionMatrix = glm::mat4(1.f);
};

// Base class for shading fragments. This shader is called once the fragment
// actually passes the depth test.
class FragmentShader {
public:
  virtual ~FragmentShader() = default;

  virtual Fragment shadeSingle(const ShadingGeometry &in) = 0;
};

// Shades all fragments as the geometry's unlit color vertex attribute.
class InputColorShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) override;
};

// Shades all fragments as the underlying normal in world coordinates.
class NormalColorShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) override;
};

// Shades all fragments in a single, constant color.
class SingleColorShader : public FragmentShader {
public:
  SingleColorShader(const glm::vec4 initialColor) : color(initialColor) {}

  Fragment shadeSingle(const ShadingGeometry &in) override;

  inline void setColor(const glm::vec4 &color) { this->color = color; }

private:
  glm::vec4 color;
};

class TextureShader : public FragmentShader {
public:
  TextureShader(std::shared_ptr<Texture> texture) : mode(Texture::LookupMode::CLAMP), texture(texture) {}

  Fragment shadeSingle(const ShadingGeometry &in) override;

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
};

class SkyboxVertexShader : public VertexShader {
public:
  VertexOut transformSingle(const Vertex &in) override;

  // This needs to be updated after every camera update.
  glm::mat4 inverseViewProjection;
};

class SkyboxFragmentShader : public FragmentShader {
public:
  SkyboxFragmentShader(const glm::vec3& sky,
                       const glm::vec3& horizon,
                       const glm::vec3& ground) : sky(sky), horizon(horizon), ground(ground) {}

  Fragment shadeSingle(const ShadingGeometry& in) override;

private:
  glm::vec3 sky, horizon, ground;
};

} // namespace gfx1993
#endif