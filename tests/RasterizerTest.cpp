#include <GUnit.h>

#include <limits>

#include <iostream>
#include <glm/ext.hpp>
#include <glm/gtc/epsilon.hpp>

#include "Rasterizer.h"
#include "Shader.h"
#include "Viewport.h"
#include "Pipeline.h"

namespace gfx1993 {
namespace {

using glm::ivec2;
using glm::vec4;

// Simple pass-through shader.
class TestVertShader : public VertexShader {
public:
  VertexOut transformSingle(const Vertex &in) override {
    return VertexOut{.clipPosition = in.position, .color = in.color };
  }
};

class TestFragShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry& in) override {
    return Fragment {.color = in.color, .discard=false };
  }
};

class DiscardFragShader : public FragmentShader {
public:
  Fragment shadeSingle(const ShadingGeometry &in) {
    Fragment out;
    out.color = vec4(1,0,1,1);
    out.discard = true;
    return out;
  }
};

constexpr int TEST_W=4;
constexpr int TEST_H=4;
constexpr int TEST_PIXELS=TEST_W*TEST_H;

}  // namespace

GTEST("Rasterizer Test") {
  Rasterizer rasterizer;

  auto frameBuffer = std::make_shared<Framebuffer>(TEST_W, TEST_H);
  auto depthBuffer =
  std::make_shared<Depthbuffer>(TEST_W, TEST_H);
  auto viewport = std::make_shared<Viewport>(0,0,TEST_W, TEST_H);

  SHOULD("Draw screen filling quad") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = nullptr;
    config.viewport = viewport;
    config.depthWrite = false;
     
    config.vertexShader = std::make_shared<DefaultVertexTransform>();
    config.fragmentShader = std::make_shared<SingleColorShader>(vec4(1,0,0,1));

    rasterizer.drawScreenFillingQuad(config);

    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.processed == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.fragmentsDrawn == TEST_PIXELS);
    EXPECT(frameBuffer->getPixel(ivec2(0,0)) == vec4(1,0,0,1));
  }

  SHOULD("Not draw to depth buffer when depth write is disabled") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    config.viewport = viewport;
    config.depthWrite = false;
     
    depthBuffer->clear(2.0f);

    config.vertexShader = std::make_shared<DefaultVertexTransform>();
    config.fragmentShader = std::make_shared<SingleColorShader>(vec4(1,0,0,1));

    rasterizer.drawScreenFillingQuad(config);

    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.processed == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.fragmentsDrawn == TEST_PIXELS);

    for (int x = 0; x < TEST_W; ++x) {
      for (int y = 0; y < TEST_H; ++y) {
        const ivec2 px(x, y);
        EXPECT(frameBuffer->getPixel(px) == vec4(1,0,0,1));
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
    config.fragmentShader = std::make_shared<SingleColorShader>(vec4(1,0,0,1));

    rasterizer.drawScreenFillingQuad(config);

    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.processed == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.fragmentsDrawn == TEST_PIXELS);

    for (int x = 0; x < TEST_W; ++x) {
      for (int y = 0; y < TEST_H; ++y) {
        const ivec2 px(x, y);

        EXPECT(frameBuffer->getPixel(px) == vec4(1,0,0,1));
        // Not sure what the actual value is.
        EXPECT(depthBuffer->getDepth(px) != -1);
      }
    }
  }

  SHOULD("Not rasterize discarded fragments.") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    config.viewport = viewport;
     
    frameBuffer->clear(vec4(1,0,0,1));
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

        EXPECT(frameBuffer->getPixel(px) == vec4(1,0,0,1));
        EXPECT(depthBuffer->getDepth(px) == std::numeric_limits<float>::max());
      }
    }
  }

  SHOULD("Rasterize only to viewport area") {
    RenderConfig config;
    config.framebuffer = frameBuffer;
    config.depthbuffer = depthBuffer;
    config.viewport = std::make_shared<Viewport>(1, 1, TEST_W-2, TEST_H-2);

    const vec4 red = vec4(1,0,0,1);
    const vec4 blue = vec4(0,1,0,1);

    frameBuffer->clear(red);
    depthBuffer->clear(100.f);


    config.vertexShader = std::make_shared<DefaultVertexTransform>();
    config.fragmentShader = std::make_shared<SingleColorShader>(blue);

    rasterizer.drawScreenFillingQuad(config);

    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.processed == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().screenFillingQuad.fragmentsDrawn == (TEST_W-2)*(TEST_H-2));

    // EXPECT(frameBuffer->getPixel(0,0) == red);
    // EXPECT(frameBuffer->getPixel(1,0) == blue);

    // First and last row are outside the viewport and should be all red.
    for (int x = 0; x < TEST_W; ++x) {
      EXPECT(frameBuffer->getPixel(x, 0) == red);
      EXPECT(frameBuffer->getPixel(x, TEST_H-1) == red);
      EXPECT(depthBuffer->getDepth(x, 0) == 100.f);
      EXPECT(depthBuffer->getDepth(x, TEST_H-1) == 100.f);
    }

    // Other rows should have a 1px border.
    for (int y = 1; y < TEST_H-2; ++y) {
      EXPECT(frameBuffer->getPixel(0, y) == red);
      EXPECT(frameBuffer->getPixel(TEST_W-1, y) == red);
      EXPECT(depthBuffer->getDepth(0, y) == 100.f);
      EXPECT(depthBuffer->getDepth(TEST_W-1, y) == 100.f);

      for (int x = 1; x < TEST_W-2; ++x) {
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

    const vec4 red = vec4(1,0,0,1);

    frameBuffer->clear(red);
    depthBuffer->clear(10.f);

    config.vertexShader = std::make_shared<TestVertShader>();
    config.fragmentShader = std::make_shared<TestFragShader>();

    config.pointSize = 3;

    // Draw a single black point at the center of the screen.
    VertexList points{ Vertex(vec4(0,0,-1,1)) };
    IndexList indices{ 0 };  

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
    const vec4 black(0,0,0,1);
    for (int x = 0; x < 3; ++x) {
      for (int y = 0; y < 3; ++y) {
        EXPECT(frameBuffer->getPixel(1+x, 1+y) == black);
        EXPECT(depthBuffer->getDepth(1+x, 1+y) == 0.f);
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
      const VertexList vertices{Vertex(vec4(-1, -1, 0, 1), white), Vertex(vec4(1, -1, 0, 1), white),
                                Vertex(vec4(1, 1, 0, 1), white), Vertex(vec4(-1, 1, 0, 1), white)};
      rasterizer.resetDebugInfo();
      rasterizer.drawTriangles(config, vertices, IndexList{0, 1, 2, 0, 2, 3});

      int pixels = 0;
      for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
          pixels += fb->getPixel(x, y) == white;
      EXPECT(pixels == size * size);
      EXPECT(rasterizer.getDebugInfo().triangles.drawn == 2);
      // Pixels on the shared diagonal are covered by both triangles.
      EXPECT(rasterizer.getDebugInfo().triangles.fragmentsDrawn >= static_cast<uint32_t>(size * size));
      EXPECT(rasterizer.getDebugInfo().triangles.fragmentsDrawn <= static_cast<uint32_t>(size * size + 2 * size));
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

    const vec4 red = vec4(1,0,0,1);

    frameBuffer->clear(red);
    depthBuffer->clear(10.f);

    config.vertexShader = std::make_shared<TestVertShader>();
    config.fragmentShader = std::make_shared<TestFragShader>();

    // This will cover everything in our 4x4 framebuffer.
    config.pointSize = 5;

    // Draw a single black point at the center of the screen.
    VertexList points{ Vertex(vec4(0,0,-1,1)) };
    IndexList indices{ 0 };  

    ASSERT(config.isValid());

    rasterizer.drawPoints(config, points, indices);

    EXPECT(rasterizer.getDebugInfo().points.drawn == 1);
    EXPECT(rasterizer.getDebugInfo().points.fragmentsDrawn == 1);   

    // Only the 1x1 pixel area (i.e. the point clipped against the viewport) is
    // filled with black and depth is set.
    const vec4 black(0,0,0,1);
    for (int x = 0; x < TEST_W; ++x) {
      for (int y = 0; y < TEST_H; ++y) {
        if (x == 2 && y == 2) {
          EXPECT(frameBuffer->getPixel(x, y) == black);
          EXPECT(depthBuffer->getDepth(x, y) == 0.f);
        }
        else {
          EXPECT(frameBuffer->getPixel(x, y) == red);
          EXPECT(depthBuffer->getDepth(x,y) == 10.f);
        }
      }
    }
  }
}

}  // namespace gfx1993
