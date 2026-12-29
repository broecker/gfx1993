#include "RenderConfig.h"

#include <iostream>

namespace gfx1993 {
void RenderConfig::clearBuffers(const glm::vec4 &clearColor) {
  if (framebuffer)
    framebuffer->clear(clearColor);
  if (depthbuffer)
    depthbuffer->clear();
}

void RenderConfig::clearBuffers(uint8_t clearIndex) {
  if (indexedFramebuffer)
    indexedFramebuffer->clear(clearIndex);
  if (depthbuffer)
    depthbuffer->clear();
}

bool RenderConfig::hasValidShaderConfiguration() const {
  if (vertexShader == nullptr) {
#if GFX1993_VERBOSE_RENDER_CONFIG
    std::cout << "[RenderConfig] No vertex shader attached!\n";
#endif
    return false;
  }

  if (indexedFramebuffer ? indexShader == nullptr : fragmentShader == nullptr) {
#if GFX1993_VERBOSE_RENDER_CONFIG
    std::cout << "[RenderConfig] No "
              << (indexedFramebuffer ? "index" : "fragment")
              << " shader attached!\n";
#endif
    return false;
  }

  return true;
}

bool RenderConfig::hasValidRenderOutput() const {
  // Make sure we have a viewport and at least a single render target.
  if (!framebuffer && !indexedFramebuffer && !depthbuffer) {
#if GFX1993_VERBOSE_RENDER_CONFIG
    std::cout
        << "[RenderConfig] Error: no Framebuffer or Depthbuffer attached.\n";
#endif
    return false;
  }

  if (framebuffer && indexedFramebuffer) {
#if GFX1993_VERBOSE_RENDER_CONFIG
    std::cout << "[RenderConfig] Error: both a Framebuffer and an "
                 "IndexedFramebuffer attached.\n";
#endif
    return false;
  }

  if (!viewport) {
#if GFX1993_VERBOSE_RENDER_CONFIG
    std::cout << "[RenderConfig] Error: No viewport attached.\n";
#endif
    return false;
  }

  // If there are both a frame and a depth buffer, check that they have the same
  // dimensions.
  const glm::ivec2 size = bufferSize();
  if (depthbuffer &&
      size != glm::ivec2(depthbuffer->getWidth(), depthbuffer->getHeight())) {
#if GFX1993_VERBOSE_RENDER_CONFIG
    std::cout << "[RenderConfig] Error: Framebuffer [" << size.x << "x"
              << size.y << "] and Depthbuffer [" << depthbuffer->getWidth()
              << "x" << depthbuffer->getHeight()
              << "] have differing resolutions\n.";
#endif
    return false;
  }

  // Make sure the viewport fits the render target.
  return viewport->origin.x + viewport->size.x <= size.x &&
         viewport->origin.y + viewport->size.y <= size.y;
}

glm::ivec2 RenderConfig::bufferSize() const {
  if (framebuffer) {
    return {framebuffer->getWidth(), framebuffer->getHeight()};
  }
  if (indexedFramebuffer) {
    return {indexedFramebuffer->getWidth(), indexedFramebuffer->getHeight()};
  }
  return {depthbuffer->getWidth(), depthbuffer->getHeight()};
}

bool RenderConfig::isValid() const {
  bool oddPointSize = (pointSize % 2 ==1);
#if GFX1993_VERBOSE_RENDER_CONFIG
  if (!oddPointSize) {
    std::cout << "[RenderConfig] pointSize must be odd!\n";
  }
#endif


  return hasValidRenderOutput() && hasValidShaderConfiguration() && oddPointSize;
}

} // namespace gfx1993