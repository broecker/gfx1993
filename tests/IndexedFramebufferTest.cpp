#include <GUnit.h>

#include <algorithm>
#include <random>

#include <glm/ext.hpp>

#include "IndexedFramebuffer.h"
#include "Pipeline.h"
#include "Rasterizer.h"
#include "Shader.h"
#include "TiledRasterizer.h"
#include "Viewport.h"

namespace gfx1993 {
namespace {

using glm::ivec2;
using glm::vec2;
using glm::vec3;
using glm::vec4;

constexpr int W = 157, H = 90; // not whole tiles

// Passes everything through.
class PassVertShader : public VertexShader {
public:
  VertexOut transformSingle(const Vertex &in) override {
    VertexOut out;
    out.clipPosition = in.position;
    out.worldPosition = vec3(in.position);
    out.worldNormal = in.normal;
    out.color = in.color;
    out.texcoord = in.texcoord;
    return out;
  }
  std::shared_ptr<VertexShader> snapshot() const override {
    return std::make_shared<PassVertShader>(*this);
  }
};

// All that an IndexShader can do: a ramp, holes, and mixing with what is there.
class RampShader : public IndexShader {
public:
  void shadeSpan(const ShadingSpan &span, uint8_t *pixels,
                 bool *holes) override {
    for (int i = 0; i < span.size; ++i) {
      const auto shade = static_cast<uint8_t>(span.color(i).r * 255.f);
      if (cutHoles && static_cast<int>(span.texcoord(i).x * 7) % 2) {
        holes[i] = true;
      } else {
        pixels[i] = exclusiveOr ? pixels[i] ^ shade : shade;
      }
    }
  }
  std::shared_ptr<IndexShader> snapshot() const override {
    return std::make_shared<RampShader>(*this);
  }
  bool cutHoles = false, exclusiveOr = false;
};

RenderConfig makeConfig(bool depth = true) {
  RenderConfig config;
  config.indexedFramebuffer = std::make_shared<IndexedFramebuffer>(W, H);
  if (depth) {
    config.depthbuffer = std::make_shared<Depthbuffer>(W, H);
    config.depthbuffer->clear();
  } else {
    config.depthTest = config.depthWrite = false;
  }
  config.viewport = std::make_shared<Viewport>(0, 0, W, H);
  config.cullBackFaces = false;
  config.vertexShader = std::make_shared<PassVertShader>();
  config.indexShader = std::make_shared<SingleIndexShader>(1);
  return config;
}

struct Geometry {
  VertexList vertices;
  IndexList indices;
};

Geometry randomTriangles(std::mt19937 &rng, unsigned int count, float size) {
  std::uniform_real_distribution<float> at(-1.2f, 1.2f), off(-size, size),
      unit(0.f, 1.f);
  Geometry g;
  for (unsigned int i = 0; i < count; ++i) {
    const vec3 center(at(rng), at(rng), at(rng));
    for (unsigned int k = 0; k < 3; ++k) {
      g.indices.push_back(3 * i + k);
      g.vertices.emplace_back(
          vec4(center + vec3(off(rng), off(rng), off(rng)), 1), vec3(0, 0, 1),
          vec4(unit(rng), 0, 0, 1), vec2(unit(rng), unit(rng)));
    }
  }
  return g;
}

} // namespace

GTEST("Indexed framebuffer") {
  SHOULD("Clear all of it or a rectangle") {
    IndexedFramebuffer fb(5, 4);
    EXPECT(fb.getWidth() == 5u);
    EXPECT(fb.getHeight() == 4u);
    fb.clear(7);
    fb.clear(9, {1, 2}, {3, 3});
    for (int y = 0; y < 4; ++y) {
      for (int x = 0; x < 5; ++x) {
        const bool inside = x >= 1 && x <= 3 && y >= 2;
        EXPECT(fb.getPixel({x, y}) == (inside ? 9 : 7));
      }
    }
  }

  SHOULD("Show the colors of the palette") {
    IndexedFramebuffer fb(2, 1);
    fb.getPixels()[1] = 200;
    // A gray ramp by default.
    EXPECT_TRUE(fb.getUint8RgbaBuffer() ==
                std::vector<uint8_t>({0, 0, 0, 255, 200, 200, 200, 255}));
    // The pixels follow the palette.
    fb.palette[200] = {1, 2, 3, 4};
    EXPECT_TRUE(fb.getUint8RgbaBuffer() ==
                std::vector<uint8_t>({0, 0, 0, 255, 1, 2, 3, 4}));
  }

  SHOULD("Need an index shader, and no other framebuffer") {
    RenderConfig config = makeConfig();
    EXPECT(config.isValid());
    config.fragmentShader = std::make_shared<InputColorShader>();
    config.indexShader = nullptr;
    EXPECT(!config.isValid());
    config = makeConfig();
    config.framebuffer = std::make_shared<Framebuffer>(W, H);
    EXPECT(!config.isValid());
    config = makeConfig();
    config.depthbuffer = std::make_shared<Depthbuffer>(W, H + 1);
    EXPECT(!config.isValid());
    config = makeConfig();
    config.viewport = std::make_shared<Viewport>(1, 0, W, H);
    EXPECT(!config.isValid());
  }

  SHOULD("Cover the same pixels as a framebuffer") {
    std::mt19937 rng(3);
    const Geometry g = randomTriangles(rng, 40, 0.5f);
    RenderConfig indexed = makeConfig(), colored = makeConfig();
    colored.indexedFramebuffer = nullptr;
    colored.framebuffer = std::make_shared<Framebuffer>(W, H);
    colored.fragmentShader = std::make_shared<SingleColorShader>(vec4(1));
    const auto draw = [&](RenderConfig &config) {
      Rasterizer r;
      r.drawTriangles(config, g.vertices, g.indices);
      r.drawLines(config, g.vertices, {0, 4, 7, 11, 12, 16});
      r.drawPoints(config, g.vertices, g.indices);
      return r.getDebugInfo();
    };
    const DebugInfo a = draw(indexed), b = draw(colored);
    int covered = 0;
    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        const bool drawn = colored.framebuffer->getPixel(x, y) == vec4(1);
        EXPECT(indexed.indexedFramebuffer->getPixel({x, y}) == (drawn ? 1 : 0));
        EXPECT(indexed.depthbuffer->getDepth(x, y) ==
               colored.depthbuffer->getDepth(x, y));
        covered += drawn;
      }
    }
    EXPECT(covered > W * H / 10);
    EXPECT(a.triangles.fragmentsDrawn == b.triangles.fragmentsDrawn);
    EXPECT(a.triangles.fragmentsDiscarded == b.triangles.fragmentsDiscarded);
    EXPECT(a.lines.fragmentsDrawn == b.lines.fragmentsDrawn);
    EXPECT(a.points.fragmentsDrawn == b.points.fragmentsDrawn);
  }

  SHOULD("Leave pixels and their depth alone in holes") {
    RenderConfig config = makeConfig();
    config.clearBuffers(5);
    auto shader = std::make_shared<RampShader>();
    shader->cutHoles = true;
    config.indexShader = shader;
    // Over all of the viewport. texcoord.x goes from 0 to 1 across it, so there
    // are 7 stripes, and every other one is a hole (with 8, an edge would be on
    // a pixel center).
    Vertex a(vec4(-1, -1, 0, 1), vec4(1)), b(vec4(3, -1, 0, 1), vec4(1)),
        c(vec4(-1, 3, 0, 1), vec4(1));
    b.texcoord = vec2(2, 0);
    Rasterizer r;
    r.drawTriangles(config, {a, b, c}, {0, 1, 2});
    int holes = 0;
    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        const bool hole = static_cast<int>((x + 0.5f) / W * 7) % 2;
        EXPECT(config.indexedFramebuffer->getPixel({x, y}) == (hole ? 5 : 255));
        // The triangle is at 0.5, give or take the rounding.
        EXPECT((config.depthbuffer->getDepth(x, y) < 0.6f) == !hole);
        holes += hole;
      }
    }
    const auto &counts = r.getDebugInfo().triangles;
    EXPECT(counts.fragmentsDiscarded == static_cast<uint32_t>(holes));
    EXPECT(counts.fragmentsDrawn == static_cast<uint32_t>(W * H - holes));
  }

  SHOULD("Let a shader mix with what is there") {
    RenderConfig config = makeConfig(false);
    config.clearBuffers(0x0f);
    auto shader = std::make_shared<RampShader>();
    shader->exclusiveOr = true;
    config.indexShader = shader;
    const VertexList vertices{Vertex(vec4(-1, -1, 0, 1), vec4(1)),
                              Vertex(vec4(3, -1, 0, 1), vec4(1)),
                              Vertex(vec4(-1, 3, 0, 1), vec4(1))};
    Rasterizer r;
    const uint8_t *pixels = config.indexedFramebuffer->getPixels();
    r.drawTriangles(config, vertices, {0, 1, 2});
    EXPECT(std::count(pixels, pixels + W * H, 0xf0) == W * H);
    r.drawTriangles(config, vertices, {0, 1, 2});
    EXPECT(std::count(pixels, pixels + W * H, 0x0f) == W * H);
  }

  SHOULD("Draw the same in tiles") {
    TiledRasterizer tiled;
    for (unsigned int seed = 1; seed <= 6; ++seed) {
      const auto draw = [&](Rasterizer &r) {
        std::mt19937 rng(seed);
        const Geometry small = randomTriangles(rng, 1500, 0.1f),
                       large = randomTriangles(rng, 40, 1.2f);
        RenderConfig config = makeConfig();
        auto ramp = std::make_shared<RampShader>();
        config.indexShader = ramp;
        r.clearBuffers(config, 3);
        r.drawTriangles(config, large.vertices, large.indices);
        ramp->cutHoles = true; // The draw before must not notice.
        r.drawTriangles(config, small.vertices, small.indices);
        ramp->exclusiveOr = true;
        r.drawLines(config, large.vertices, large.indices);
        config.perspectiveCorrect = config.depthTest = false;
        r.drawTriangles(config, small.vertices, small.indices);
        config.pointSize = 3;
        r.drawPoints(config, small.vertices, small.indices);
        config.indexShader = std::make_shared<SingleIndexShader>(77);
        config.depthTest = true;
        r.drawScreenFillingQuad(config, 0.6f);
        // Only depth, in between.
        RenderConfig depthOnly = config;
        depthOnly.indexedFramebuffer = nullptr;
        depthOnly.fragmentShader = std::make_shared<InputColorShader>();
        r.drawTriangles(depthOnly, large.vertices, large.indices);
        config.indexShader = ramp;
        r.drawTriangles(config, large.vertices, large.indices);
        r.flush();
        return config;
      };
      Rasterizer immediate;
      const RenderConfig a = draw(immediate), b = draw(tiled);
      const uint8_t *pa = a.indexedFramebuffer->getPixels(),
                    *pb = b.indexedFramebuffer->getPixels();
      EXPECT_TRUE(std::equal(pa, pa + W * H, pb));
      bool sameDepth = true;
      for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
          sameDepth &=
              a.depthbuffer->getDepth(x, y) == b.depthbuffer->getDepth(x, y);
        }
      }
      EXPECT_TRUE(sameDepth);
      EXPECT_TRUE(immediate.getDebugInfo().triangles.fragmentsDrawn > 0u);
    }
  }
}

} // namespace gfx1993
