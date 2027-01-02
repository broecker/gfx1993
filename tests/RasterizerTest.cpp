#include <GUnit.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <vector>

#include <glm/ext.hpp>
#include <glm/gtc/epsilon.hpp>
#include <iostream>

#include "Pipeline.h"
#include "Rasterizer.h"
#include "Shader.h"
#include "Viewport.h"

namespace gfx1993 {
namespace {

using glm::ivec2;
using glm::vec4;

// Simple pass-through shader.
class TestVertShader : public VertexShader {
public:
  VertexOut transformSingle(const Vertex &in) override {
    return VertexOut{.clipPosition = in.position, .color = in.color};
  }
};

class TestFragShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) override {
    return Fragment{.color = in.color, .discard = false};
  }
};

class DiscardFragShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) {
    Fragment out;
    out.color = vec4(1, 0, 1, 1);
    out.discard = true;
    return out;
  }
};

// Passes clip position and texture coordinates through.
class TexcoordVertShader : public VertexShader {
public:
  VertexOut transformSingle(const Vertex &in) override {
    VertexOut out{};
    out.clipPosition = in.position;
    out.texcoord = in.texcoord;
    return out;
  }
};

// Writes the interpolated texture coordinates and depth as color.
class TexcoordDepthFragShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) override {
    return Fragment{.color = vec4(in.texcoord, in.depth, 1), .discard = false};
  }
};

// Draws triangles with corners in window coordinates, y down, and counts how
// often each pixel is covered.
class Coverage {
public:
  Coverage(int w, int h) : size(w, h) {
    config.framebuffer = std::make_shared<Framebuffer>(w, h);
    config.viewport = std::make_shared<Viewport>(0, 0, w, h);
    config.depthTest = config.depthWrite = config.cullBackFaces = false;
    config.vertexShader = std::make_shared<TexcoordVertShader>();
    config.fragmentShader = std::make_shared<CountingFragShader>(counts, size);
  }

  const std::vector<int> &draw(const std::vector<glm::vec2> &corners,
                               const IndexList &indices) {
    VertexList vertices;
    for (const glm::vec2 &p : corners) {
      vertices.emplace_back(
          vec4(p.x * 2 / size.x - 1, 1 - p.y * 2 / size.y, 0, 1));
    }
    counts.assign(size.x * size.y, 0);
    Rasterizer().drawTriangles(config, vertices, indices);
    return counts;
  }

private:
  struct CountingFragShader : FragmentShader {
    CountingFragShader(std::vector<int> &counts, const ivec2 &size)
        : counts(counts), size(size) {}
    Fragment shadeSingle(const ShadingGeometry &in) override {
      ++counts[in.windowCoord.y * size.x + in.windowCoord.x];
      return Fragment{vec4(1)};
    }
    std::vector<int> &counts;
    ivec2 size;
  };

  ivec2 size;
  std::vector<int> counts;
  RenderConfig config;
};

constexpr int TEST_W = 4;
constexpr int TEST_H = 4;
constexpr int TEST_PIXELS = TEST_W * TEST_H;

} // namespace

GTEST("Rasterizer Test") {
  Rasterizer rasterizer;

  auto frameBuffer = std::make_shared<Framebuffer>(TEST_W, TEST_H);
  auto depthBuffer = std::make_shared<Depthbuffer>(TEST_W, TEST_H);
  auto viewport = std::make_shared<Viewport>(0, 0, TEST_W, TEST_H);

  SHOULD("Draw screen filling quad") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = nullptr;
    config.viewport = viewport;
    config.depthWrite = false;

    config.vertexShader = std::make_shared<DefaultVertexTransform>();
    config.fragmentShader =
        std::make_shared<SingleColorShader>(vec4(1, 0, 0, 1));

    rasterizer.drawScreenFillingQuad(config);

    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.processed == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.fragmentsDrawn ==
           TEST_PIXELS);
    EXPECT(frameBuffer->getPixel(ivec2(0, 0)) == vec4(1, 0, 0, 1));
  }

  SHOULD("Not draw to depth buffer when depth write is disabled") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    config.viewport = viewport;
    config.depthWrite = false;

    depthBuffer->clear(2.0f);

    config.vertexShader = std::make_shared<DefaultVertexTransform>();
    config.fragmentShader =
        std::make_shared<SingleColorShader>(vec4(1, 0, 0, 1));

    rasterizer.drawScreenFillingQuad(config);

    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.processed == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.fragmentsDrawn ==
           TEST_PIXELS);

    for (int x = 0; x < TEST_W; ++x) {
      for (int y = 0; y < TEST_H; ++y) {
        const ivec2 px(x, y);
        EXPECT(frameBuffer->getPixel(px) == vec4(1, 0, 0, 1));
        EXPECT(depthBuffer->getDepth(px) == 2.0f);
      }
    }
  }

  SHOULD("Draw to buffers when depth test is disabled") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    config.viewport = viewport;
    // That's an odd combination though.
    config.depthWrite = true;
    config.depthTest = false;

    depthBuffer->clear(-1.0f);

    config.vertexShader = std::make_shared<DefaultVertexTransform>();
    config.fragmentShader =
        std::make_shared<SingleColorShader>(vec4(1, 0, 0, 1));

    rasterizer.drawScreenFillingQuad(config);

    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.processed == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.fragmentsDrawn ==
           TEST_PIXELS);

    for (int x = 0; x < TEST_W; ++x) {
      for (int y = 0; y < TEST_H; ++y) {
        const ivec2 px(x, y);

        EXPECT(frameBuffer->getPixel(px) == vec4(1, 0, 0, 1));
        EXPECT(depthBuffer->getDepth(px) == 0.f);
      }
    }
  }

  SHOULD("Draw screen filling quad at the given depth") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    config.viewport = viewport;
    config.vertexShader = std::make_shared<DefaultVertexTransform>();
    config.fragmentShader =
        std::make_shared<SingleColorShader>(vec4(1, 0, 0, 1));

    const vec4 black(0, 0, 0, 1);
    const vec4 red(1, 0, 0, 1);

    // Something was already drawn at a depth of 0.5 in a single pixel; the rest
    // is empty.
    const ivec2 occluder(1, 2);
    const auto clear = [&] {
      frameBuffer->clear(black);
      depthBuffer->clear();
      depthBuffer->plot(occluder, 0.5f);
    };

    // At the far plane, the quad is drawn behind it.
    clear();
    rasterizer.drawScreenFillingQuad(config, 1.f);
    for (int x = 0; x < TEST_W; ++x) {
      for (int y = 0; y < TEST_H; ++y) {
        const ivec2 px(x, y);
        const bool hidden = px == occluder;
        EXPECT(frameBuffer->getPixel(px) == (hidden ? black : red));
        EXPECT(depthBuffer->getDepth(px) == (hidden ? 0.5f : 1.f));
      }
    }

    // By default, it is drawn at the near plane and covers everything.
    clear();
    rasterizer.drawScreenFillingQuad(config);
    for (int x = 0; x < TEST_W; ++x) {
      for (int y = 0; y < TEST_H; ++y) {
        const ivec2 px(x, y);
        EXPECT(frameBuffer->getPixel(px) == red);
        EXPECT(depthBuffer->getDepth(px) == 0.f);
      }
    }
  }

  SHOULD("Not rasterize discarded fragments.") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    config.viewport = viewport;

    frameBuffer->clear(vec4(1, 0, 0, 1));
    depthBuffer->clear();

    config.vertexShader = std::make_shared<DefaultVertexTransform>();
    config.fragmentShader = std::make_shared<DiscardFragShader>();

    rasterizer.drawScreenFillingQuad(config);

    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.processed == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.fragmentsDrawn == 0);

    for (int x = 0; x < TEST_W; ++x) {
      for (int y = 0; y < TEST_H; ++y) {
        const ivec2 px(x, y);

        EXPECT(frameBuffer->getPixel(px) == vec4(1, 0, 0, 1));
        EXPECT(depthBuffer->getDepth(px) == std::numeric_limits<float>::max());
      }
    }
  }

  SHOULD("Rasterize only to viewport area") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    config.viewport = std::make_shared<Viewport>(1, 1, TEST_W - 2, TEST_H - 2);

    const vec4 red = vec4(1, 0, 0, 1);
    const vec4 blue = vec4(0, 1, 0, 1);

    frameBuffer->clear(red);
    depthBuffer->clear(100.f);

    config.vertexShader = std::make_shared<DefaultVertexTransform>();
    config.fragmentShader = std::make_shared<SingleColorShader>(blue);

    rasterizer.drawScreenFillingQuad(config);

    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.processed == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.fragmentsDrawn ==
           (TEST_W - 2) * (TEST_H - 2));

    // EXPECT(frameBuffer->getPixel(0,0) == red);
    // EXPECT(frameBuffer->getPixel(1,0) == blue);

    // First and last row are outside the viewport and should be all red.
    for (int x = 0; x < TEST_W; ++x) {
      EXPECT(frameBuffer->getPixel(x, 0) == red);
      EXPECT(frameBuffer->getPixel(x, TEST_H - 1) == red);
      EXPECT(depthBuffer->getDepth(x, 0) == 100.f);
      EXPECT(depthBuffer->getDepth(x, TEST_H - 1) == 100.f);
    }

    // Other rows should have a 1px border.
    for (int y = 1; y < TEST_H - 2; ++y) {
      EXPECT(frameBuffer->getPixel(0, y) == red);
      EXPECT(frameBuffer->getPixel(TEST_W - 1, y) == red);
      EXPECT(depthBuffer->getDepth(0, y) == 100.f);
      EXPECT(depthBuffer->getDepth(TEST_W - 1, y) == 100.f);

      for (int x = 1; x < TEST_W - 2; ++x) {
        EXPECT(frameBuffer->getPixel(x, y) == blue);
        EXPECT(depthBuffer->getDepth(x, y) < 1.f);
      }
    }
  }

  SHOULD("Draw fat points") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    config.viewport = viewport;

    const vec4 red = vec4(1, 0, 0, 1);

    frameBuffer->clear(red);
    depthBuffer->clear(10.f);

    config.vertexShader = std::make_shared<TestVertShader>();
    config.fragmentShader = std::make_shared<TestFragShader>();

    config.pointSize = 3;

    // Draw a single black point at the center of the screen.
    VertexList points{Vertex(vec4(0, 0, -1, 1))};
    IndexList indices{0};

    ASSERT(config.isValid());

    rasterizer.drawPoints(config, points, indices);

    // Top row and left column are red (clear color) and depth is is not set.
    for (int x = 0; x < TEST_W; ++x) {
      EXPECT(frameBuffer->getPixel(x, 0) == red);
      EXPECT(depthBuffer->getDepth(x, 0) == 10.f);
    }
    for (int y = 0; y < TEST_H; ++y) {
      EXPECT(frameBuffer->getPixel(0, y) == red);
      EXPECT(depthBuffer->getDepth(0, y) == 10.f);
    }

    EXPECT(rasterizer.getDebugInfo().points.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().points.fragmentsDrawn == 9);

    // The 3x3 pixel area (i.e. the point) is filled with black and depth is
    // set.
    const vec4 black(0, 0, 0, 1);
    for (int x = 0; x < 3; ++x) {
      for (int y = 0; y < 3; ++y) {
        EXPECT(frameBuffer->getPixel(1 + x, 1 + y) == black);
        EXPECT(depthBuffer->getDepth(1 + x, 1 + y) == 0.f);
      }
    }
  }

  SHOULD("Count each triangle once when drawn, not once per scanline row") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    config.viewport = viewport;

    frameBuffer->clear(vec4(0));
    depthBuffer->clear();

    config.vertexShader = std::make_shared<TestVertShader>();
    config.fragmentShader = std::make_shared<TestFragShader>();

    // Three separate triangles, each covering the full TEST_W x TEST_H
    // framebuffer and therefore spanning every scanline row. Regression test
    // for a bug where debugInfo.triangles.drawn was incremented once per
    // scanline row inside the (parallel) row-fill loop instead of once per
    // triangle -- with that bug, `drawn` would come out as (rows * 3) rather
    // than 3.
    VertexList vertices;
    IndexList indices;
    for (int t = 0; t < 3; ++t) {
      vertices.push_back(Vertex(vec4(-1, -1, 0, 1), vec4(1, 1, 1, 1)));
      vertices.push_back(Vertex(vec4(1, -1, 0, 1), vec4(1, 1, 1, 1)));
      vertices.push_back(Vertex(vec4(0, 1, 0, 1), vec4(1, 1, 1, 1)));
      indices.push_back(t * 3 + 0);
      indices.push_back(t * 3 + 1);
      indices.push_back(t * 3 + 2);
    }

    ASSERT(config.isValid());

    rasterizer.drawTriangles(config, vertices, indices);

    EXPECT(rasterizer.getDebugInfo().triangles.backfaceCulled == 0);
    EXPECT(rasterizer.getDebugInfo().triangles.drawn == 3);
    EXPECT(rasterizer.getDebugInfo().triangles.fragmentsDrawn > 0);
  }

  SHOULD("Draw triangles of either winding when back-face culling is off") {
    // Regression test: the coverage test in drawTriangle() only accepted one
    // screen-space winding, so back faces were dropped even with
    // cullBackFaces = false.
    constexpr int W = 16, H = 16;
    auto fb = std::make_shared<Framebuffer>(W, H);
    auto db = std::make_shared<Depthbuffer>(W, H);
    RenderConfig config;
    config.framebuffer = fb;
    config.depthbuffer = db;
    config.viewport = std::make_shared<Viewport>(0, 0, W, H);
    config.vertexShader = std::make_shared<TestVertShader>();
    config.fragmentShader = std::make_shared<TestFragShader>();
    ASSERT(config.isValid());

    const vec4 white(1, 1, 1, 1);
    const VertexList vertices{Vertex(vec4(-1, -1, 0, 1), white),
                              Vertex(vec4(1, -1, 0, 1), white),
                              Vertex(vec4(0, 1, 0, 1), white)};
    auto coverage = [&](const IndexList &indices) {
      fb->clear(vec4(0, 0, 0, 1));
      db->clear();
      rasterizer.drawTriangles(config, vertices, indices);
      int pixels = 0;
      for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
          pixels += fb->getPixel(x, y) == white;
      return pixels;
    };
    const IndexList front{0, 1, 2}, back{0, 2, 1};

    config.cullBackFaces = false;
    const int frontPixels = coverage(front);
    EXPECT(frontPixels > 0);
    EXPECT(coverage(back) == frontPixels);

    config.cullBackFaces = true;
    EXPECT(coverage(front) == frontPixels);
    EXPECT(coverage(back) == 0);
    EXPECT(rasterizer.getDebugInfo().triangles.backfaceCulled == 1);
  }

  SHOULD("Fill small and large triangles completely") {
    // Small triangles are shaded on the calling thread, large ones (bounding
    // box of at least GFX1993_PARALLEL_SHADE_TRIANGLE_MIN_PIXELS pixels) across
    // the thread pool. Both must cover every pixel of a quad exactly once and
    // count every fragment.
    for (const int size : {16, 128}) {
      auto fb = std::make_shared<Framebuffer>(size, size);
      auto db = std::make_shared<Depthbuffer>(size, size);
      RenderConfig config;
      config.framebuffer = fb;
      config.depthbuffer = db;
      config.depthTest = false;
      config.viewport = std::make_shared<Viewport>(0, 0, size, size);
      config.vertexShader = std::make_shared<TestVertShader>();
      config.fragmentShader = std::make_shared<TestFragShader>();
      ASSERT(config.isValid());

      fb->clear(vec4(0, 0, 0, 1));
      db->clear();
      const vec4 white(1, 1, 1, 1);
      const VertexList vertices{
          Vertex(vec4(-1, -1, 0, 1), white), Vertex(vec4(1, -1, 0, 1), white),
          Vertex(vec4(1, 1, 0, 1), white), Vertex(vec4(-1, 1, 0, 1), white)};
      rasterizer.resetDebugInfo();
      rasterizer.drawTriangles(config, vertices, IndexList{0, 1, 2, 0, 2, 3});

      int pixels = 0;
      for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
          pixels += fb->getPixel(x, y) == white;
      EXPECT(pixels == size * size);
      EXPECT(rasterizer.getDebugInfo().triangles.drawn == 2);
      // Also the pixels on the shared diagonal are covered only once.
      EXPECT(rasterizer.getDebugInfo().triangles.fragmentsDrawn ==
             static_cast<uint32_t>(size * size));
    }
  }

  SHOULD("Cover every pixel of a mesh exactly once") {
    // The corners are off by a random part of a cell, but not by so much that
    // the mesh folds over. In some rounds they are at pixel centers, so that
    // many edges go through centers.
    // Neighbors share their edges: no gaps, and no pixel twice.
    constexpr int CELLS = 12, SIZE = 40;
    Coverage coverage(SIZE, SIZE);
    std::mt19937 rng(1993);
    std::uniform_real_distribution<float> unit(-1.f, 1.f);
    for (int round = 0; round < 30; ++round) {
      const bool atCenters = round % 3 == 1;
      std::vector<glm::vec2> corners;
      for (int j = 0; j <= CELLS; ++j) {
        for (int i = 0; i <= CELLS; ++i) {
          glm::vec2 p = glm::vec2(i, j) * float(SIZE) / float(CELLS);
          if (i > 0 && i < CELLS && j > 0 && j < CELLS) {
            p += glm::vec2(unit(rng), unit(rng)) * float(SIZE) / float(CELLS) *
                 (atCenters ? 0.08f : 0.2f);
            if (atCenters) {
              p = glm::floor(p) + 0.5f;
            }
          }
          corners.push_back(p);
        }
      }
      IndexList indices;
      for (unsigned int j = 0; j < CELLS; ++j) {
        for (unsigned int i = 0; i < CELLS; ++i) {
          const unsigned int a = j * (CELLS + 1) + i, b = a + 1,
                             c = b + CELLS + 1, d = c - 1;
          // Either winding, next to each other.
          const IndexList cell = rng() % 2 ? IndexList{a, b, c, a, d, c}
                                           : IndexList{a, c, b, a, c, d};
          indices.insert(indices.end(), cell.begin(), cell.end());
        }
      }
      const std::vector<int> &counts = coverage.draw(corners, indices);
      EXPECT(std::count(counts.begin(), counts.end(), 1) == SIZE * SIZE);
    }
  }

  SHOULD("Cover the pixels whose centers are inside") {
    constexpr int SIZE = 32;
    Coverage coverage(SIZE, SIZE);
    const auto box = [&](float x0, float y0, float x1, float y1) {
      const std::vector<int> counts = coverage.draw(
          {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, {0, 1, 2, 0, 2, 3});
      int left = SIZE, top = SIZE, right = -1, bottom = -1, total = 0;
      for (int y = 0; y < SIZE; ++y) {
        for (int x = 0; x < SIZE; ++x) {
          if (counts[y * SIZE + x]) {
            left = std::min(left, x), right = std::max(right, x);
            top = std::min(top, y), bottom = std::max(bottom, y);
            total += counts[y * SIZE + x];
          }
        }
      }
      EXPECT(total ==
             std::max(right - left + 1, 0) * std::max(bottom - top + 1, 0));
      return vec4(left, top, right, bottom);
    };
    // As large as it is, also away from the edges of the viewport.
    EXPECT(box(8, 4, 24, 12) == vec4(8, 4, 23, 11));
    // Corners between the pixels count: an edge moves on when it passes a
    // center, not when its corner enters the next pixel.
    EXPECT(box(8.4f, 4.4f, 24.4f, 12.4f) == vec4(8, 4, 23, 11));
    EXPECT(box(8.6f, 4.6f, 24.6f, 12.6f) == vec4(9, 5, 24, 12));
    // Exactly on the centers: the left and top edges have theirs.
    EXPECT(box(8.5f, 4.5f, 24.5f, 12.5f) == vec4(8, 4, 23, 11));
    // Between two centers it covers nothing.
    EXPECT(box(8.6f, 4, 9.4f, 12) == vec4(SIZE, SIZE, -1, -1));
  }

  SHOULD("Interpolate at the centers of the pixels") {
    constexpr int SIZE = 16;
    RenderConfig config;
    config.framebuffer = std::make_shared<Framebuffer>(SIZE, SIZE);
    config.viewport = std::make_shared<Viewport>(0, 0, SIZE, SIZE);
    config.depthTest = config.depthWrite = false;
    config.vertexShader = std::make_shared<TexcoordVertShader>();
    config.fragmentShader = std::make_shared<TexcoordDepthFragShader>();
    // Texture coordinates and depth from 0 to 1 across the screen.
    VertexList vertices;
    for (const glm::vec2 uv :
         {glm::vec2(0, 1), glm::vec2(1, 1), glm::vec2(1, 0), glm::vec2(0, 0)}) {
      Vertex v(vec4(uv.x * 2 - 1, 1 - uv.y * 2, uv.x * 2 - 1, 1));
      v.texcoord = uv;
      vertices.push_back(v);
    }
    rasterizer.drawTriangles(config, vertices, {0, 1, 2, 0, 2, 3});
    for (int y = 0; y < SIZE; ++y) {
      for (int x = 0; x < SIZE; ++x) {
        const float u = (x + 0.5f) / SIZE, v = (y + 0.5f) / SIZE;
        EXPECT(glm::all(glm::epsilonEqual(config.framebuffer->getPixel(x, y),
                                          vec4(u, v, u, 1), 1e-5f)));
      }
    }
  }

  SHOULD("Not draw zero-area triangles") {
    constexpr int W = 16, H = 16;
    auto fb = std::make_shared<Framebuffer>(W, H);
    RenderConfig config;
    config.framebuffer = fb;
    config.viewport = std::make_shared<Viewport>(0, 0, W, H);
    config.depthTest = false;
    config.depthWrite = false;
    config.cullBackFaces = false;
    config.vertexShader = std::make_shared<TestVertShader>();
    config.fragmentShader = std::make_shared<TestFragShader>();
    ASSERT(config.isValid());

    // Three collinear points along the diagonal.
    const vec4 white(1, 1, 1, 1);
    const VertexList vertices{Vertex(vec4(-1, -1, 0, 1), white),
                              Vertex(vec4(0, 0, 0, 1), white),
                              Vertex(vec4(1, 1, 0, 1), white)};
    rasterizer.drawTriangles(config, vertices, IndexList{0, 1, 2});

    EXPECT(rasterizer.getDebugInfo().triangles.fragmentsDrawn == 0);
  }

  SHOULD("Clip fat points against viewport") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    // A 1x1 px viewport.
    config.viewport = std::make_shared<Viewport>(2, 2, 1, 1);

    const vec4 red = vec4(1, 0, 0, 1);

    frameBuffer->clear(red);
    depthBuffer->clear(10.f);

    config.vertexShader = std::make_shared<TestVertShader>();
    config.fragmentShader = std::make_shared<TestFragShader>();

    // This will cover everything in our 4x4 framebuffer.
    config.pointSize = 5;

    // Draw a single black point at the center of the screen.
    VertexList points{Vertex(vec4(0, 0, -1, 1))};
    IndexList indices{0};

    ASSERT(config.isValid());

    rasterizer.drawPoints(config, points, indices);

    EXPECT(rasterizer.getDebugInfo().points.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().points.fragmentsDrawn == 1);

    // Only the 1x1 pixel area (i.e. the point clipped against the viewport) is
    // filled with black and depth is set.
    const vec4 black(0, 0, 0, 1);
    for (int x = 0; x < TEST_W; ++x) {
      for (int y = 0; y < TEST_H; ++y) {
        if (x == 2 && y == 2) {
          EXPECT(frameBuffer->getPixel(x, y) == black);
          EXPECT(depthBuffer->getDepth(x, y) == 0.f);
        } else {
          EXPECT(frameBuffer->getPixel(x, y) == red);
          EXPECT(depthBuffer->getDepth(x, y) == 10.f);
        }
      }
    }
  }

  SHOULD("Interpolate lines all the way to the end point") {
    // Regression test: Bresenham takes max(dx, dy) steps, but the line
    // parameter was divided by the Euclidean length, so attributes and depth f
    // a 45 degree line stopped at ~0.707 of the way.
    constexpr int SIZE = 101;
    auto fb = std::make_shared<Framebuffer>(SIZE, SIZE);
    RenderConfig config;
    config.framebuffer = fb;
    config.viewport = std::make_shared<Viewport>(0, 0, SIZE, SIZE);
    config.depthTest = false;
    config.depthWrite = false;
    config.vertexShader = std::make_shared<TexcoordVertShader>();
    config.fragmentShader = std::make_shared<TexcoordDepthFragShader>();
    ASSERT(config.isValid());

    // Window coordinates (10,10) to: horizontal, vertical, diagonal and hallow
    // end points, and back up again.
    const auto toNdc = [](const ivec2 &p) {
      return vec4((p.x + 0.5f) * 2.f / SIZE - 1.f,
                  1.f - (p.y + 0.5f) * 2.f / SIZE, 0.f, 1.f);
    };
    const ivec2 start(10, 10);
    for (const ivec2 end : {ivec2(90, 10), ivec2(10, 90), ivec2(90, 90),
                            ivec2(90, 40), ivec2(0, 0)}) {
      Vertex a(toNdc(start)), b(toNdc(end));
      a.position.z = -1.f; // Window depth 0.
      b.position.z = 1.f;  // Window depth 1.
      a.texcoord = glm::vec2(0);
      b.texcoord = glm::vec2(1);

      fb->clear(vec4(-1));
      rasterizer.drawLines(config, {a, b}, {0, 1});

      const vec4 first = fb->getPixel(start), last = fb->getPixel(end);
      EXPECT(glm::all(glm::epsilonEqual(first, vec4(0, 0, 0, 1), 1e-5f)));
      EXPECT(glm::all(glm::epsilonEqual(last, vec4(1, 1, 1, 1), 1e-5f)));
    }
  }

  SHOULD("Interpolate attributes perspective-correctly if enabled") {
    constexpr int SIZE = 101;
    auto fb = std::make_shared<Framebuffer>(SIZE, SIZE);
    RenderConfig config;
    config.framebuffer = fb;
    config.viewport = std::make_shared<Viewport>(0, 0, SIZE, SIZE);
    config.depthTest = false;
    config.depthWrite = false;
    config.cullBackFaces = false;
    config.vertexShader = std::make_shared<TexcoordVertShader>();
    config.fragmentShader = std::make_shared<TexcoordDepthFragShader>();
    ASSERT(config.isValid());

    // Builds a clip space vertex from its position after the perspective
    // divide.
    const auto makeVertex = [](float x, float y, float z, float w, float u) {
      Vertex v(vec4(glm::vec3(x, y, z) * w, w));
      v.texcoord = glm::vec2(u, 0);
      return v;
    };

    // The left edge is at w=1, the right edge at w=rightW. Halfway across the
    // screen, the perspective-correct u is (0.5 * 1/rightW) / (0.5 * 1/1 + 0. *
    // 1/rightW) = 1 / (1 + rightW).
    const auto drawCenter = [&](float rightW, bool drawAsLine) {
      fb->clear(vec4(-1));
      if (drawAsLine) {
        rasterizer.drawLines(config,
                             {makeVertex(-0.9f, 0, 0, 1, 0),
                              makeVertex(0.9f, 0, 0.5f, rightW, 1)},
                             {0, 1});
      } else {
        rasterizer.drawTriangles(config,
                                 {makeVertex(-0.9f, -0.9f, 0, 1, 0),
                                  makeVertex(0.9f, -0.9f, 0.5f, rightW, 1),
                                  makeVertex(0.9f, 0.9f, 0.5f, rightW, 1),
                                  makeVertex(-0.9f, 0.9f, 0, 1, 0)},
                                 {0, 1, 2, 0, 2, 3});
      }
      return fb->getPixel(SIZE / 2, SIZE / 2);
    };

    for (const bool drawAsLine : {false, true}) {
      config.perspectiveCorrect = true;
      const vec4 correct = drawCenter(4.f, drawAsLine);
      const vec4 correctEqualW = drawCenter(1.f, drawAsLine);
      config.perspectiveCorrect = false;
      const vec4 affine = drawCenter(4.f, drawAsLine);
      const vec4 affineEqualW = drawCenter(1.f, drawAsLine);

      EXPECT(glm::epsilonEqual(correct.x, 0.2f, 0.01f));
      EXPECT(glm::epsilonEqual(affine.x, 0.5f, 0.01f));

      // Depth is linear in screen space and must not depend on the mode.
      EXPECT(glm::epsilonEqual(correct.z, 0.625f, 0.01f));
      EXPECT(correct.z == affine.z);

      // Without perspective (all w are equal), both modes agree.
      EXPECT(glm::epsilonEqual(correctEqualW.x, affineEqualW.x, 1e-5f));
    }
  }

  SHOULD("Not shade triangle fragments that fail the depth test") {
    class CountingFragShader : public FragmentShader {
    public:
      Fragment shadeSingle(const ShadingGeometry &in) override {
        ++count;
        return Fragment{in.color};
      }
      int count = 0;
    };

    RenderConfig config;
    config.framebuffer = std::make_shared<Framebuffer>(TEST_W, TEST_H);
    config.depthbuffer = std::make_shared<Depthbuffer>(TEST_W, TEST_H);
    config.viewport = std::make_shared<Viewport>(0, 0, TEST_W, TEST_H);
    config.cullBackFaces = false;
    config.vertexShader = std::make_shared<TestVertShader>();
    auto shader = std::make_shared<CountingFragShader>();
    config.fragmentShader = shader;

    const VertexList vertices{Vertex(vec4(-1, -1, 0, 1)),
                              Vertex(vec4(1, -1, 0, 1)),
                              Vertex(vec4(1, 1, 0, 1))};

    // The triangle is at depth 0.5, behind everything drawn so far.
    config.depthbuffer->clear(0.25f);
    rasterizer.resetDebugInfo();
    rasterizer.drawTriangles(config, vertices, {0, 1, 2});
    const auto &counts = rasterizer.getDebugInfo().triangles;
    EXPECT(shader->count == 0);
    EXPECT(counts.fragmentsDrawn == 0u);
    EXPECT(counts.fragmentsDiscarded > 0u);

    // Without the depth test, the same fragments are drawn.
    const auto covered = counts.fragmentsDiscarded;
    config.depthTest = false;
    rasterizer.resetDebugInfo();
    rasterizer.drawTriangles(config, vertices, {0, 1, 2});
    EXPECT(shader->count == static_cast<int>(covered));
    EXPECT(counts.fragmentsDrawn == covered);
  }

  SHOULD("Shade spans as single fragments") {
    // Hides a shader's shadeSpan(), so that shadeSingle() is used.
    class OneByOne : public FragmentShader {
    public:
      explicit OneByOne(std::shared_ptr<FragmentShader> shader)
          : shader(std::move(shader)) {}
      Fragment shadeSingle(const ShadingGeometry &in) override {
        return shader->shadeSingle(in);
      }
      std::shared_ptr<FragmentShader> shader;
    };
    // Overrides only shadeSingle(): it has to be used, too.
    class Inverted : public InputColorShader {
    public:
      Fragment shadeSingle(const ShadingGeometry &in) override {
        return Fragment{vec4(1) - in.color};
      }
    };

    constexpr int SIZE = 150; // longer than one span
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> at(-1.5f, 1.5f), unit(0.f, 1.f);
    VertexList vertices;
    IndexList indices;
    for (unsigned int i = 0; i < 90; ++i) {
      const float w = 0.5f + unit(rng);
      vertices.emplace_back(vec4(glm::vec3(at(rng), at(rng), at(rng)) * w, w),
                            glm::vec3(at(rng), at(rng), 1.f),
                            vec4(unit(rng), unit(rng), unit(rng), unit(rng)),
                            glm::vec2(unit(rng), unit(rng)));
      indices.push_back(i);
    }
    auto transform = std::make_shared<DefaultVertexTransform>();
    transform->modelMatrix = transform->viewMatrix =
        transform->projectionMatrix = glm::mat4(1.f);
    const std::shared_ptr<FragmentShader> shaders[] = {
        std::make_shared<InputColorShader>(),
        std::make_shared<NormalColorShader>(),
        std::make_shared<SingleColorShader>(vec4(0.2f, 0.4f, 0.6f, 0.5f)),
        std::make_shared<TextureShader>(
            Texture::makeCheckerboard(16, 16, 2, vec4(1), vec4(0, 0, 0, 1))),
        std::make_shared<UVShader>(),
        std::make_shared<Inverted>()};

    for (const auto &shader : shaders) {
      for (const bool blend : {false, true}) {
        const auto draw = [&](std::shared_ptr<FragmentShader> with) {
          RenderConfig config;
          config.framebuffer = std::make_shared<Framebuffer>(SIZE, SIZE);
          config.depthbuffer = std::make_shared<Depthbuffer>(SIZE, SIZE);
          config.viewport = std::make_shared<Viewport>(0, 0, SIZE, SIZE);
          config.cullBackFaces = false;
          config.alphaBlending = blend;
          config.vertexShader = transform;
          config.fragmentShader = std::move(with);
          config.clearBuffers(vec4(0, 0, 0, 1));
          rasterizer.drawTriangles(config, vertices, indices);
          return config.framebuffer->getUint8RgbaBuffer();
        };
        const auto spans = draw(shader);
        EXPECT_TRUE(spans == draw(std::make_shared<OneByOne>(shader)));
        // Not an empty picture.
        EXPECT_TRUE(std::count(spans.begin(), spans.end(), 0) <
                    SIZE * SIZE * 3);
      }
    }
  }

  SHOULD("Give the visible pixels of a row to the shader") {
    // Notes what it gets, and discards every third pixel of a span.
    class SpanShader : public FragmentShader {
    public:
      Fragment shadeSingle(const ShadingGeometry &) override {
        return Fragment{vec4(1), true};
      }
      void shadeSpan(const ShadingSpan &span, Fragment *out) override {
        for (int i = 0; i < span.size; ++i) {
          pixels.push_back(span.windowCoord(i));
          right &=
              glm::epsilonEqual(span.texcoord(i).x,
                                (span.windowCoord(i).x + 0.5f) / 100, 1e-5f) &&
              span.depth(i) == 0.5f;
          out[i] = Fragment{vec4(1), i % 3 == 0};
        }
        sizes.push_back(span.size);
      }
      std::vector<ivec2> pixels;
      std::vector<int> sizes;
      bool right = true;
    };
    auto shader = std::make_shared<SpanShader>();
    RenderConfig config;
    config.framebuffer = std::make_shared<Framebuffer>(100, 1);
    config.depthbuffer = std::make_shared<Depthbuffer>(100, 1);
    config.viewport = std::make_shared<Viewport>(0, 0, 100, 1);
    config.vertexShader = std::make_shared<TexcoordVertShader>();
    config.fragmentShader = shader;
    config.framebuffer->clear(vec4(0));
    config.depthbuffer->clear(1.f);
    // Hidden from 10 to 19, and at 40.
    for (int x = 10; x < 20; ++x) {
      config.depthbuffer->plot(x, 0, 0.25f);
    }
    config.depthbuffer->plot(40, 0, 0.25f);
    // One triangle over all of the viewport; texcoord.x is 0 to 1 across it.
    Vertex a(vec4(-1, -1, 0, 1)), b(vec4(3, -1, 0, 1)), c(vec4(-1, 3, 0, 1));
    b.texcoord = glm::vec2(2, 0);
    rasterizer.resetDebugInfo();
    rasterizer.drawTriangles(config, {a, b, c}, {0, 1, 2});

    EXPECT(shader->right);
    int next = 0;
    for (const ivec2 &p : shader->pixels) {
      next = next == 10 ? 20 : next == 40 ? 41 : next;
      EXPECT(p == ivec2(next, 0));
      ++next;
    }
    EXPECT(next == 100);
    int start = 0, drawn = 0;
    for (const int size : shader->sizes) {
      for (int i = 0; i < size; ++i) {
        const ivec2 p = shader->pixels[start + i];
        const bool kept = i % 3 != 0;
        EXPECT(config.framebuffer->getPixel(p) == vec4(kept ? 1 : 0));
        EXPECT(config.depthbuffer->getDepth(p) == (kept ? 0.5f : 1.f));
        drawn += kept;
      }
      start += size;
    }
    const auto &counts = rasterizer.getDebugInfo().triangles;
    EXPECT(counts.fragmentsDrawn == static_cast<uint32_t>(drawn));
    EXPECT(counts.fragmentsDiscarded == static_cast<uint32_t>(100 - drawn));
  }

  SHOULD("Use the current matrices for every draw") {
    // Both on the calling thread and spread across the pool.
    for (const size_t vertexCount :
         {size_t{1}, size_t{GFX1993_PARALLEL_TRANSFORM_MIN_VERTICES}}) {
      auto transform = std::make_shared<DefaultVertexTransform>();
      transform->viewMatrix = transform->projectionMatrix = glm::mat4(1.f);

      RenderConfig config;
      config.framebuffer = std::make_shared<Framebuffer>(TEST_W, TEST_H);
      config.viewport = std::make_shared<Viewport>(0, 0, TEST_W, TEST_H);
      config.vertexShader = transform;
      config.fragmentShader = std::make_shared<TestFragShader>();

      const vec4 black(0, 0, 0, 1), white(1);
      const VertexList vertices(vertexCount, Vertex(vec4(0, 0, 0, 1), white));
      const auto drawAt = [&](float x) {
        config.framebuffer->clear(black);
        transform->modelMatrix =
            glm::translate(glm::mat4(1.f), glm::vec3(x, 0, 0));
        rasterizer.drawPoints(config, vertices, {0});
      };

      drawAt(-0.75f);
      EXPECT(config.framebuffer->getPixel(0, 2) == white);
      EXPECT(config.framebuffer->getPixel(3, 2) == black);
      drawAt(0.75f);
      EXPECT(config.framebuffer->getPixel(0, 2) == black);
      EXPECT(config.framebuffer->getPixel(3, 2) == white);
    }
  }

  SHOULD("Keep lines on the viewport's edges inside it") {
    // The buffers are larger than the viewport, so that pixels drawn outside
    // of it can be seen instead of being written past the end of the buffers.
    constexpr int BUFFER_SIZE = TEST_W + 2;
    RenderConfig config;
    config.framebuffer =
        std::make_shared<Framebuffer>(BUFFER_SIZE, BUFFER_SIZE);
    config.depthbuffer =
        std::make_shared<Depthbuffer>(BUFFER_SIZE, BUFFER_SIZE);
    config.viewport = std::make_shared<Viewport>(0, 0, TEST_W, TEST_H);
    config.vertexShader = std::make_shared<TestVertShader>();
    config.fragmentShader = std::make_shared<TestFragShader>();

    const vec4 black(0, 0, 0, 1), white(1);
    config.framebuffer->clear(black);
    config.depthbuffer->clear(1.f);

    // Around the border of NDC, and one line that is clipped at the bottom.
    const VertexList vertices{
        Vertex(vec4(-1, -1, 0, 1), white), Vertex(vec4(1, -1, 0, 1), white),
        Vertex(vec4(1, 1, 0, 1), white), Vertex(vec4(-1, 1, 0, 1), white),
        Vertex(vec4(0, 0, 0, 1), white), Vertex(vec4(0, -3, 0, 1), white)};
    rasterizer.drawLines(config, vertices, {0, 1, 1, 2, 2, 3, 3, 0, 4, 5});

    for (int y = 0; y < BUFFER_SIZE; ++y) {
      for (int x = 0; x < BUFFER_SIZE; ++x) {
        const bool inside = x < TEST_W && y < TEST_H;
        const bool border =
            inside && (x == 0 || y == 0 || x == TEST_W - 1 || y == TEST_H - 1);
        if (border) {
          EXPECT(config.framebuffer->getPixel(x, y) == white);
          EXPECT(config.depthbuffer->getDepth(x, y) == 0.5f);
        } else if (!inside) {
          EXPECT(config.framebuffer->getPixel(x, y) == black);
          EXPECT(config.depthbuffer->getDepth(x, y) == 1.f);
        }
      }
    }
  }

  SHOULD("Leave no cracks in a mesh that reaches out of the viewport") {
    // Neighbors share their edges, and many of those are clipped. If they don't
    // get the same corners there, cracks open. That depends on how the window
    // coordinates are rounded: at this size it shows, at 160 it doesn't.
    constexpr int CELLS = 6, SIZE = 128, ROUNDS = 60;
    RenderConfig config;
    config.framebuffer = std::make_shared<Framebuffer>(SIZE, SIZE);
    config.viewport = std::make_shared<Viewport>(0, 0, SIZE, SIZE);
    config.cullBackFaces = false;
    config.vertexShader = std::make_shared<TestVertShader>();
    config.fragmentShader = std::make_shared<TestFragShader>();

    IndexList indices;
    for (unsigned int j = 0; j < CELLS; ++j) {
      for (unsigned int i = 0; i < CELLS; ++i) {
        const unsigned int a = j * (CELLS + 1) + i, b = a + 1,
                           c = b + CELLS + 1, d = c - 1;
        for (unsigned int index : {a, b, c, a, c, d}) {
          indices.push_back(index);
        }
      }
    }

    std::mt19937 rng(1993);
    std::uniform_real_distribution<float> unit(-1.f, 1.f);
    int holes = 0;
    for (int round = 0; round < ROUNDS; ++round) {
      VertexList vertices;
      for (int j = 0; j <= CELLS; ++j) {
        for (int i = 0; i <= CELLS; ++i) {
          // From -1.8 to 1.8, off by a random part of a cell.
          const float x = (i * 2.f / CELLS - 1) * 1.8f + unit(rng) * 0.15f,
                      y = (j * 2.f / CELLS - 1) * 1.8f + unit(rng) * 0.15f,
                      w = 2.f + unit(rng);
          vertices.emplace_back(vec4(x * w, y * w, 0, w), vec4(1));
        }
      }
      config.framebuffer->clear(vec4(0));
      rasterizer.drawTriangles(config, vertices, indices);
      for (int y = 0; y < SIZE; ++y) {
        for (int x = 0; x < SIZE; ++x) {
          holes += config.framebuffer->getPixel(x, y).a < 0.5f;
        }
      }
    }
    EXPECT(holes == 0);
  }

  SHOULD("Clear the buffers and draw pixels in the viewport") {
    RenderConfig config;
    config.framebuffer = std::make_shared<Framebuffer>(8, 6);
    config.depthbuffer = std::make_shared<Depthbuffer>(8, 6);
    config.viewport = std::make_shared<Viewport>(2, 1, 4, 3);

    config.depthbuffer->clear(0.f);
    rasterizer.clearBuffers(config, vec4(0.5f));
    rasterizer.drawPixels(config, [fb = config.framebuffer](const ivec2 &first,
                                                            const ivec2 &last) {
      fb->clear(vec4(1), first, last);
    });

    for (int y = 0; y < 6; ++y) {
      for (int x = 0; x < 8; ++x) {
        const bool inside = x >= 2 && x < 6 && y >= 1 && y < 4;
        EXPECT(config.framebuffer->getPixel(x, y) == vec4(inside ? 1.f : 0.5f));
        EXPECT(config.depthbuffer->getDepth(x, y) ==
               std::numeric_limits<float>::max());
      }
    }
  }
}

} // namespace gfx1993
