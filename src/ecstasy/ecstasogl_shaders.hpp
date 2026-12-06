// OpenGL 3.3 core shaders for the Ecstasy OpenGL backend.
//
// Vertices arrive already transformed to Vulkan clip space by the shared
// native preprocessing (ecstasynative.cpp). The vertex shader only remaps
// depth from Vulkan's [0,w] to GL's [-w,w] range. The fragment shader follows
// the Vulkan material path (texture functions 0-3, alpha tests, authored LOD).

#pragma once

namespace hp2::opengl {

[[maybe_unused]] constexpr char glVertexShader[]=R"glsl(#version 330 core

layout(location = 0) in vec4 vertexPosition;
layout(location = 1) in vec3 vertexTexture;
layout(location = 2) in vec4 vertexColor;

out vec3 uvq;
out vec4 color;
noperspective out vec4 colorLinear;
uniform float u_zRemap;

void main() {
    float z = u_zRemap > 0.5 ? 2.0 * vertexPosition.z - vertexPosition.w : vertexPosition.z;
    gl_Position = vec4(vertexPosition.xy, z, vertexPosition.w);
    uvq = vertexTexture;
    color = vertexColor;
    colorLinear = vertexColor;
}
)glsl";

// u_minification: -1 = PC UI (linear, level 0), -2 = hardware LOD (selected
// texture filter), otherwise the authored MMIN selector.
[[maybe_unused]] constexpr char glFragmentShader[]=R"glsl(
uniform sampler2D u_image;
uniform sampler2D u_magnified;
uniform sampler2D u_ui;
uniform sampler2D u_depthTexture;
uniform sampler2D u_palette;
uniform int u_textureFunction;
uniform int u_alphaTest;
uniform int u_minification;
uniform int u_texturing;
uniform int u_clampTopLeft;
uniform float u_lodScale;
uniform float u_lodK;
uniform float u_qScale;
uniform float u_filterScale;
uniform vec4 u_glyphBounds;
uniform int u_showcaseBlend;
uniform int u_linearColor;
uniform float u_qThreshold;
uniform float u_lodSign;

in vec3 uvq;
in vec4 color;
noperspective in vec4 colorLinear;

out vec4 fragmentColor;

#ifndef SCENE_ONLY
// PC final-image FXAA (Vulkan filterFxaa): diagonal-luma edge direction and
// two edge-aligned spans select a bounded blend. Samples u_ui.
vec4 filterFxaa(vec2 uv) {
    vec2 pixel = 1.0 / vec2(textureSize(u_ui, 0));
    vec4 center = textureLod(u_ui, uv, 0.0);
    const vec3 luma = vec3(0.299, 0.587, 0.114);
    float middle = dot(center.rgb, luma);
    float nw = dot(textureLod(u_ui, uv + vec2(-1.0, -1.0) * pixel, 0.0).rgb, luma);
    float ne = dot(textureLod(u_ui, uv + vec2(1.0, -1.0) * pixel, 0.0).rgb, luma);
    float sw = dot(textureLod(u_ui, uv + vec2(-1.0, 1.0) * pixel, 0.0).rgb, luma);
    float se = dot(textureLod(u_ui, uv + vec2(1.0, 1.0) * pixel, 0.0).rgb, luma);
    float low = min(middle, min(min(nw, ne), min(sw, se)));
    float high = max(middle, max(max(nw, ne), max(sw, se)));
    if (high - low < max(0.03125, high * 0.125)) return center;
    vec2 direction = vec2(sw + se - nw - ne, nw + sw - ne - se);
    float reduction = max((nw + ne + sw + se) * (0.25 / 8.0), 1.0 / 128.0);
    direction = clamp(direction / (min(abs(direction.x), abs(direction.y)) + reduction),
        vec2(-8.0), vec2(8.0)) * pixel;
    vec3 narrow = 0.5 * (textureLod(u_ui, uv - direction / 6.0, 0.0).rgb +
        textureLod(u_ui, uv + direction / 6.0, 0.0).rgb);
    vec3 wide = narrow * 0.5 + 0.25 * (textureLod(u_ui, uv - direction * 0.5, 0.0).rgb +
        textureLod(u_ui, uv + direction * 0.5, 0.0).rgb);
    float candidate = dot(wide, luma);
    return vec4(candidate < low || candidate > high ? narrow : wide, center.a);
}

#endif

void main() {
#ifndef SCENE_ONLY
    // Native black-and-white feedback (Vulkan texture function 9): read the
    // green channel of the current frame copy.
    if (u_textureFunction == 9) {
        float green = texelFetch(u_ui, ivec2(gl_FragCoord.xy), 0).g;
        fragmentColor = vec4(green, green, green, 1.0);
        return;
    }
    // Native destination filter (Vulkan texture function 10): subtract the
    // authored FilterGrey source from the current frame copy.
    if (u_textureFunction == 10) {
        vec2 uv = uvq.xy / uvq.z;
        float lod = -log2(abs(uvq.z)) * u_lodScale + u_lodK;
        vec4 texel = u_minification == -2 ? textureGrad(u_image, uv, dFdx(uv), dFdy(uv)) :
            lod <= 0.0 ? textureLod(u_magnified, uv, 0.0) :
            textureLod(u_image, uv, u_minification < 2 ? 0.0 : lod);
        vec3 source = floor(clamp((texel.rgb * 255.0) * color.rgb, 0.0, 255.0));
        vec3 destination = round(texelFetch(u_ui, ivec2(gl_FragCoord.xy), 0).rgb * 255.0);
        vec3 result = floor((destination * 128.0 + (destination - source) * (u_filterScale * 128.0)) / 128.0);
        fragmentColor = vec4(clamp(result, 0.0, 255.0) / 255.0,
            texel.a * color.a * (255.0 / 128.0));
        return;
    }
    // Depth-of-field taps and composite (Vulkan texture functions 7 and 8).
    // Both sample the bound source and store RGB with opaque alpha; the
    // destination blend equation supplies the weighting.
    if (u_textureFunction == 7 || u_textureFunction == 8) {
        fragmentColor = vec4(textureLod(u_ui, uvq.xy / uvq.z, 0.0).rgb, 1.0);
        return;
    }
    // Fog / focus-mask palette passes (Vulkan texture functions 5 and 6).
    // The palette is indexed by the top byte of the reversed native depth.
    if (u_textureFunction == 5 || u_textureFunction == 6) {
        float depth = texelFetch(u_depthTexture, ivec2(gl_FragCoord.xy), 0).r;
        uint sourceDepth = uint(round(clamp(1.0 - depth, 0.0, 1.0) * u_lodScale));
        fragmentColor = texelFetch(u_palette, ivec2(int(min(sourceDepth >> 8u, 255u)), 0), 0);
        return;
    }
    // Final-image FXAA (4) and brightness/contrast/gamma correction (11).
    // u_alphaTest = brightness, u_lodScale = contrast / 100, u_minification = gamma.
    if (u_textureFunction == 4 || u_textureFunction == 11) {
        vec2 target = uvq.xy / uvq.z;
        vec4 pixel = u_textureFunction == 4 ? filterFxaa(target) : textureLod(u_ui, target, 0.0);
        vec3 corrected = clamp((pixel.rgb - 0.5) * u_lodScale + 0.5 + float(u_alphaTest) / 100.0, 0.0, 1.0);
        fragmentColor = vec4(pow(corrected, vec3(100.0 / float(u_minification))), pixel.a);
        return;
    }
#endif
#ifdef SCENE_PLAIN
    // Common world draw: no linear colour, Q-scale, glyph bounds, top-left
    // clamp or showcase blend, so none of that is compiled or interpolated.
    vec4 tint = color;
    float q = uvq.z;
#ifdef MIN_FLAT
    float lod = (abs(q) - u_qThreshold) * u_lodSign >= 0.0 ? 0.0 : 1.0;
#else
    float lod = -log2(abs(q)) * u_lodScale + u_lodK;
#endif
    vec2 uv = uvq.xy / uvq.z;
#else
    vec4 tint = u_linearColor != 0 ? colorLinear : color;
    float q = u_qScale == 0.0 ? uvq.z : gl_FragCoord.w * u_qScale;
#ifdef MIN_FLAT
    float lod = (abs(q) - u_qThreshold) * u_lodSign >= 0.0 ? 0.0 : 1.0;
#else
    float lod = -log2(abs(q)) * u_lodScale + u_lodK;
#endif
    vec2 uv = uvq.xy / uvq.z;
    if (u_glyphBounds.z > 0.0) {
        uv = clamp(uv, u_glyphBounds.xy, u_glyphBounds.zw);
    }
    if (u_clampTopLeft != 0) {
        vec2 extent = vec2(textureSize(u_image, 0));
        uv = clamp(uv, vec2(0.5) / extent, vec2(1.5) / extent);
    }
#endif

#ifdef PROBE_CONSTUV
    uv = vec2(0.5); lod = 0.0;
#endif
#ifdef PROBE_MATHONLY
    vec4 sampleColor = vec4(fract(uv * 7.0 + lod), fract(lod), 1.0);
#else
    vec4 sampleColor = vec4(1.0);
#if !defined(SCENE_ONLY) || !defined(NO_TEXTURE)
#if !defined(SCENE_ONLY) || defined(MIN_UI)
    if (u_minification == -1) sampleColor = textureLod(u_ui, uv, 0.0);
    else
#endif
#if !defined(SCENE_ONLY) || defined(MIN_GRAD)
    if (u_minification == -2) sampleColor = textureGrad(u_image, uv, dFdx(uv), dFdy(uv));
    else
#endif
#if !defined(SCENE_ONLY) || defined(MIN_LOD)
#ifdef MIN_FLAT
    // Authored selectors 0/1 sample level 0 whichever filter applies;
    // lod only decides magnification vs minification (see u_qThreshold).
    sampleColor = lod <= 0.0 ? textureLod(u_magnified, uv, 0.0) : textureLod(u_image, uv, 0.0);
#else
    sampleColor = lod <= 0.0 ? textureLod(u_magnified, uv, 0.0) :
        textureLod(u_image, uv, u_minification < 2 ? 0.0 : lod);
#endif
#else
    ;
#endif
#endif
#endif
    sampleColor.a *= 255.0 / 128.0;

    vec4 result;
#if defined(SCENE_ONLY) && defined(NO_TEXTURE)
    result = vec4(tint.rgb * (128.0 / 255.0), tint.a);
#else
#ifndef SCENE_ONLY
    if (u_texturing == 0) result = vec4(tint.rgb * (128.0 / 255.0), tint.a);
    else
#endif
    if (u_textureFunction == 0) result = sampleColor * tint;
    else if (u_textureFunction == 1) result = sampleColor;
    else if (u_textureFunction == 2) result = vec4(sampleColor.rgb * tint.rgb + tint.a, sampleColor.a + tint.a);
    else result = vec4(sampleColor.rgb * tint.rgb + tint.a, sampleColor.a);
#endif

#if !defined(SCENE_ONLY) || defined(ALPHA_TEST)
    if (u_alphaTest == 1 && result.a == 0.0) discard;
    if (u_alphaTest == 2 && floor(clamp(result.a * 128.0, 0.0, 255.0)) <= 48.0) discard;
#endif
#ifndef SCENE_PLAIN
    if (u_showcaseBlend != 0) {
        // GS TEX0_2 TCC1/TFX0 gives 8-bit Cs and As before ALPHA_2; the fixed
        // ONE+ONE blend then sums the premultiplied value.
        vec3 source = floor(clamp(result.rgb * 255.0, vec3(0.0), vec3(255.0))) / 255.0;
        float sourceAlpha = floor(clamp(result.a * 128.0, 0.0, 255.0)) / 128.0;
        result.rgb = source * sourceAlpha;
    }
#endif
    fragmentColor = result;
}
)glsl";

} // namespace hp2::opengl
