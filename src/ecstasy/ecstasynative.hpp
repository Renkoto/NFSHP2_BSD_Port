// Shared native draw preprocessing.
//
// The Vulkan backend transforms every draw's vertices to clip space on the
// CPU (the `position` lambda + `resolveViewport` in ecstasye.cpp) and then
// uses a near pass-through vertex shader. The OpenGL backend needs the exact
// same clip-space vertices, so this shared helper reproduces that transform
// verbatim. Keeping the math in one place guarantees the two backends produce
// identical geometry.
//
// This is the canonical transform. The Vulkan path keeps its own optimized
// inline copy (resident geometry cache, batching, instancing); migrating it to
// call this helper is a separate, verifiable step.

#pragma once

#include "indep/inc/Ecstasy.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace hp2 {

// One clip-space vertex produced by the shared preprocessing.
struct EcstasyNativeVertex {
    std::array<float,4> position{}; // clip space (x,y,z,w)
    std::array<float,3> uvq{};
    std::array<float,4> color{};    // 128-unit shader color (r,g,b,a)
};

// A fully preprocessed draw: clip-space vertices + triangle indices + the
// raster state the Vulkan backend would have bound for it.
struct EcstasyNativeDraw {
    std::vector<EcstasyNativeVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::array<float,4> viewport{};        // x,y,w,h in output pixels
    std::array<std::int32_t,4> scissor{};  // x,y,w,h in output pixels
    std::uint32_t blend{};
    float blendConstant{};
    bool depth{};
    bool depthWrite{};
    int alphaTest{};        // 0=none, 1=depth-sort, 2=authored
    int textureFunction{};
    float minification{};
    float lodScale{1.0f};   // push-constant LOD scale (1<<MMIN shift, 1 for target samples)
    float textureQScale{};  // per-draw projected-Q scale for the LOD computation
    std::array<float,2> depthRange{{0.0f,1.0f}}; // per-draw viewport depth interval (world draws)
    bool screenLinearColor{}; // showcase Gouraud colour is linear in screen space
    float lodK{};           // textureLod[1] = mipK * 0.0625
    // Authored glyph atlas cell (min u/v, max u/v). When hasGlyphBounds is
    // set the fragment shader must clamp sampling to this rectangle so higher
    // resolution filtering never bleeds into the neighbouring cell.
    std::array<float,4> glyphBounds{};
    bool hasGlyphBounds{};
    bool lineTopology{};    // indices form GL_LINES pairs (wireframe solid)
    bool valid{};
};

// Preprocess one draw command into clip-space vertices and raster state.
//   outputWidth/Height  = physical framebuffer size
//   logicalWidth/Height = design canvas size (default 644x480)
EcstasyNativeDraw EcstasyPrepareNativeDraw(const EcstasyFrame& frame,
    const EcstasyDrawCommand& draw,
    std::uint32_t outputWidth,std::uint32_t outputHeight,
    std::uint32_t logicalWidth,std::uint32_t logicalHeight);

} // namespace hp2