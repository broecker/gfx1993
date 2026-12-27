#include <GUnit.h>

#include <cstring>
#include <random>

#include <glm/ext.hpp>

#include "Pipeline.h"
#include "Shader.h"
#include "Texture.h"
#include "TiledRasterizer.h"
#include "Viewport.h"

namespace gfx1993 {
namespace {

using glm::vec2;
using glm::vec3;
using glm::vec4;

constexpr int W = 211, H = 150; // not whole tiles

struct Target {
  std::shared_ptr<Framebuffer> framebuffer =
      std::make_shared<Framebuffer>(W, H);
  std::shared_ptr<Depthbuffer> depthbuffer =
      std::make_shared<Depthbuffer>(W, H);

  bool operator==(const Target &o) const {
    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        const vec4 a = framebuffer->getPixel(x, y),
                   b = o.framebuffer->getPixel(x, y);
        const float da = depthbuffer->getDepth(x, y),
                    db = o.depthbuffer->getDepth(x, y);
        if (std::memcmp(&a, &b, sizeof a) || std::memcmp(&da, &db, sizeof da) ||
            depthbuffer->getDepthWrites(x, y) !=
                o.depthbuffer->getDepthWrites(x, y)) {
          return false;
        }
      }
    }
    return true;
  }
};

bool same(const PrimitiveDebugInfo &a, const PrimitiveDebugInfo &b) {
  return a.processed == b.processed && a.drawn == b.drawn &&
         a.backfaceCulled == b.backfaceCulled &&
         a.fragmentsDrawn == b.fragmentsDrawn &&
         a.fragmentsDiscarded == b.fragmentsDiscarded;
}

bool same(const DebugInfo &a, const DebugInfo &b) {
  return same(a.points, b.points) && same(a.lines, b.lines) &&
         same(a.triangles, b.triangles) &&
         same(a.screenFillingQuad, b.screenFillingQuad);
}

// Has no snapshot().
class PlainFragShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) override {
    return Fragment{vec4(in.depth, in.color.g, 0, 1)};
  }
};
class PlainVertShader : public VertexShader {
public:
  VertexOut transformSingle(const Vertex &in) override {
    VertexOut out;
    out.clipPosition = in.position;
    out.color = in.color;
    return out;
  }
};
// Inherits one that makes something else.
class SlicedFragShader : public InputColorShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) override {
    return Fragment{vec4(1) - in.color};
  }
};

struct Geometry {
  VertexList vertices;
  IndexList indices;
};

// Triangles all over the view volume and beyond it: small and large ones, many
// of them cut, of both windings, some with no area.
Geometry randomTriangles(std::mt19937 &rng, int count, float size) {
  std::uniform_real_distribution<float> at(-1.6f, 1.6f), off(-size, size),
      unit(0.f, 1.f);
  Geometry g;
  for (int i = 0; i < count; ++i) {
    const vec3 center(at(rng), at(rng), at(rng));
    for (int k = 0; k < 3; ++k) {
      const vec3 p =
          i % 17 == 0 ? center : center + vec3(off(rng), off(rng), off(rng));
      g.indices.push_back(static_cast<unsigned int>(g.vertices.size()));
      g.vertices.emplace_back(vec4(p, 1.f), vec3(0, 0, 1),
                              vec4(unit(rng), unit(rng), unit(rng), unit(rng)),
                              vec2(unit(rng), unit(rng)));
    }
  }
  return g;
}

// Everything at once, with settings and shaders that change between draws.
void drawScene(Rasterizer &r, const Target &target, unsigned int seed) {
  std::mt19937 rng(seed);
  RenderConfig config;
  config.framebuffer = target.framebuffer;
  config.depthbuffer = target.depthbuffer;
  config.viewport = std::make_shared<Viewport>(0, 0, W, H);
  auto transform = std::make_shared<DefaultVertexTransform>();
  transform->viewMatrix =
      glm::lookAt(vec3(0, 0.3f, 2.5f), vec3(0), vec3(0, 1, 0));
  transform->projectionMatrix = glm::perspective(1.f, float(W) / H, 0.5f, 20.f);
  transform->modelMatrix = glm::mat4(1.f);
  config.vertexShader = transform;
  auto color = std::make_shared<SingleColorShader>(vec4(0.1f, 0.2f, 0.3f, 1));
  config.fragmentShader = color;
  r.clearBuffers(config, vec4(0.5f));

  const Geometry small = randomTriangles(rng, 3000, 0.1f),
                 large = randomTriangles(rng, 60, 1.5f);

  r.drawScreenFillingQuad(config, 0.999f);
  config.fragmentShader = std::make_shared<InputColorShader>();
  r.drawTriangles(config, large.vertices, large.indices);
  // The same shader objects, changed after a draw that used them.
  config.cullBackFaces = false;
  config.fragmentShader = std::make_shared<TextureShader>(
      Texture::makeCheckerboard(16, 16, 2, vec4(1), vec4(0, 0, 0, 1)));
  r.drawTriangles(config, small.vertices, small.indices);
  transform->modelMatrix = glm::rotate(1.f, vec3(0, 1, 0));
  config.fragmentShader = color;
  color->setColor(vec4(1, 0, 0, 1));
  r.drawTriangles(config, small.vertices, small.indices);
  color->setColor(vec4(0, 1, 0, 1));
  r.drawLines(config, large.vertices, large.indices);
  // Straight into the buffers, in the middle of it all.
  config.viewport = std::make_shared<Viewport>(5, 9, 170, 77);
  r.drawPixels(config, [fb = target.framebuffer](const glm::ivec2 &first,
                                                 const glm::ivec2 &last) {
    for (int y = first.y; y <= last.y; ++y) {
      for (int x = first.x; x <= last.x; ++x) {
        fb->plot(x, y, fb->getPixel(x, y) * vec4(0.5f, 1, 1, 1));
      }
    }
  });
  config.viewport = std::make_shared<Viewport>(0, 0, W, H);
  // Blended, without depth, in the order they come.
  config.fragmentShader = std::make_shared<InputColorShader>();
  config.alphaBlending = true;
  config.depthWrite = false;
  config.perspectiveCorrect = false;
  r.drawTriangles(config, large.vertices, large.indices);
  config.depthTest = false;
  r.drawTriangles(config, small.vertices, small.indices);
  config.depthWrite = config.depthTest = true;
  config.alphaBlending = false;
  config.perspectiveCorrect = true;
  // A part of the screen.
  config.viewport = std::make_shared<Viewport>(37, 20, 101, 90);
  r.drawTriangles(config, large.vertices, large.indices);
  config.fragmentShader = std::make_shared<UVShader>();
  r.drawScreenFillingQuad(config, 0.7f);
  config.viewport = std::make_shared<Viewport>(0, 0, W, H);
  // Shaders that can't be copied, between others that can.
  config.fragmentShader = std::make_shared<SlicedFragShader>();
  r.drawTriangles(config, large.vertices, large.indices);
  config.fragmentShader = std::make_shared<InputColorShader>();
  config.vertexShader = std::make_shared<PlainVertShader>();
  r.drawTriangles(config, small.vertices, small.indices);
  config.fragmentShader = std::make_shared<PlainFragShader>();
  r.drawTriangles(config, small.vertices, small.indices);
  config.fragmentShader = std::make_shared<InputColorShader>();
  config.pointSize = 3;
  r.drawPoints(config, small.vertices, small.indices);
  r.drawLines(config, large.vertices, large.indices);
  // Depth only.
  config.framebuffer = nullptr;
  r.drawTriangles(config, large.vertices, large.indices);
  r.flush(); // before the vertices go
}

} // namespace

GTEST("Tiled drawing") {
  SHOULD("Draw the same as in immediate mode") {
    Rasterizer immediate;
    TiledRasterizer tiled;
    // Again with the same rasterizer: it keeps its memory.
    for (unsigned int seed = 1; seed <= 6; ++seed) {
      Target a, b;
      drawScene(immediate, a, seed);
      drawScene(tiled, b, seed);
      EXPECT_TRUE(a == b);
      EXPECT_TRUE(same(immediate.getDebugInfo(), tiled.getDebugInfo()));
      EXPECT_TRUE(tiled.getDebugInfo().triangles.fragmentsDrawn > 0u);
    }
  }

  SHOULD("Draw nothing before flush") {
    Target t;
    RenderConfig config;
    config.framebuffer = t.framebuffer;
    config.depthbuffer = t.depthbuffer;
    config.viewport = std::make_shared<Viewport>(0, 0, W, H);
    config.vertexShader = std::make_shared<PlainVertShader>();
    config.fragmentShader = std::make_shared<SingleColorShader>(vec4(1));
    // Over the pixel looked at.
    const VertexList vertices{
        Vertex(vec4(-1, -1, 0, 1), vec4(1)), Vertex(vec4(3, -1, 0, 1), vec4(1)),
        Vertex(vec4(-1, 3, 0, 1), vec4(1)), Vertex(vec4(1, 1, 0, 1), vec4(1))};
    const IndexList triangle{0, 1, 2};
    const glm::ivec2 pixel(W / 2, H / 2);

    TiledRasterizer r;
    const auto drawsInFlush = [&](auto &&draw) {
      config.clearBuffers(vec4(0));
      draw();
      const bool before = t.framebuffer->getPixel(pixel) == vec4(0);
      r.flush();
      return before && t.framebuffer->getPixel(pixel) == vec4(1);
    };
    EXPECT_TRUE(
        drawsInFlush([&] { r.drawTriangles(config, vertices, triangle); }));
    EXPECT_TRUE(drawsInFlush([&] { r.drawLines(config, vertices, {0, 3}); }));
    EXPECT_TRUE(drawsInFlush([&] { r.drawScreenFillingQuad(config); }));
    EXPECT_TRUE(drawsInFlush([&] { r.clearBuffers(config, vec4(1)); }));
    EXPECT_TRUE(drawsInFlush([&] {
      r.drawPixels(config, [fb = t.framebuffer](const glm::ivec2 &first,
                                                const glm::ivec2 &last) {
        fb->clear(vec4(1), first, last);
      });
    }));
  }
}

} // namespace gfx1993
