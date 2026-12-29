#include "Shader.h"

#include <algorithm>
#include <typeinfo>

using glm::mat3;
using glm::mat4;
using glm::vec3;
using glm::vec4;

namespace gfx1993 {

void DefaultVertexTransform::beginDraw() {
  modelViewProjectionMatrix = projectionMatrix * viewMatrix * modelMatrix;
}

VertexOut DefaultVertexTransform::transformSingle(const Vertex &in) {
  // mat3 normalMatrix =
  // glm::inverse(glm::transpose(glm::mat3(modelViewMatrix)));

  VertexOut result;
  result.clipPosition = modelViewProjectionMatrix * in.position;
  result.worldPosition = vec3(modelMatrix * in.position);

  // this assumes that no non-uniform scaling or shearing takes place
  result.worldNormal = mat3(modelMatrix) * in.normal;
  result.color = in.color;
  result.texcoord = in.texcoord;

  return result;
}

void FragmentShader::shadeSpan(const ShadingSpan &span, Fragment *out) {
  for (int i = 0; i < span.size; ++i) {
    out[i] = shadeSingle(span.geometry(i));
  }
}

// Shades a span with `colorOf(pixel)` instead of shadeSingle(). But not for a
// subclass of Shader: it may have overridden only shadeSingle().
template <typename Shader, typename ColorOf>
static void shadeSpanOf(Shader &shader, const ShadingSpan &span, Fragment *out,
                        ColorOf &&colorOf) {
  if (typeid(shader) != typeid(Shader)) {
    shader.FragmentShader::shadeSpan(span, out);
    return;
  }
  for (int i = 0; i < span.size; ++i) {
    out[i] = Fragment{colorOf(i)};
  }
}

void SingleIndexShader::shadeSpan(const ShadingSpan &span, uint8_t *pixels,
                                  bool *) {
  std::fill_n(pixels, span.size, index);
}

Fragment InputColorShader::shadeSingle(const ShadingGeometry &in) {
  return Fragment{in.color};
}

void InputColorShader::shadeSpan(const ShadingSpan &span, Fragment *out) {
  shadeSpanOf(*this, span, out, [&](int i) { return span.color(i); });
}

static vec4 normalColor(const vec3 &normal) {
  return vec4(abs(normalize(normal)), 1.f);
}

Fragment NormalColorShader::shadeSingle(const ShadingGeometry &in) {
  return Fragment{normalColor(in.normal)};
}

void NormalColorShader::shadeSpan(const ShadingSpan &span, Fragment *out) {
  shadeSpanOf(*this, span, out,
              [&](int i) { return normalColor(span.normal(i)); });
}

Fragment SingleColorShader::shadeSingle(const ShadingGeometry &in) {
  return Fragment{color};
}

void SingleColorShader::shadeSpan(const ShadingSpan &span, Fragment *out) {
  shadeSpanOf(*this, span, out, [&](int) { return color; });
}

Fragment TextureShader::shadeSingle(const ShadingGeometry& in) {
  return Fragment{texture->getTexel(in.texcoord, mode)};
}

void TextureShader::shadeSpan(const ShadingSpan &span, Fragment *out) {
  shadeSpanOf(*this, span, out,
              [&](int i) { return texture->getTexel(span.texcoord(i), mode); });
}

VertexOut SkyboxVertexShader::transformSingle(const Vertex &in) {
  VertexOut out;
  out.clipPosition = vec4(in.position.x, in.position.y, 1.0, 1.0);
  out.texcoord = in.texcoord;
  out.color = normalize(in.position);

  vec4 farPlanePos = inverseViewProjection * vec4(in.position.x, in.position.y, 1.f, 1.f);
  farPlanePos /= farPlanePos.w;

  vec4 cameraPos = inverseViewProjection * vec4(0, 0, 0, 1);
  cameraPos /= cameraPos.w;

  vec3 viewDir = normalize(vec3(farPlanePos) - vec3(cameraPos));
  out.varying[0] = vec4(viewDir, 0);
  out.color = vec4(viewDir, 0);
  return out;
}

Fragment SkyboxFragmentShader::shadeSingle(const ShadingGeometry& in) {
    Fragment out;

    vec3 viewDir = in.varying[0];
    vec3 V = normalize(viewDir);

    vec3 color = V;
    if (V.y > 0.0) {
      color = mix(horizon, sky, V.y);
    }
    else {
      color = mix(horizon, ground, -V.y);
    }

    out.color = vec4(color, 1.0);
    out.discard = false;

    return out;
  }

}  // namespace gfx1993