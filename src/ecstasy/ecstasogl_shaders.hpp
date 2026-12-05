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

void main() {
    gl_Position = vec4(vertexPosition.xy, 2.0 * vertexPosition.z - vertexPosition.w, vertexPosition.w);
    uvq = vertexTexture;
    color = vertexColor;
}
)glsl";

// u_minification: -1 = PC UI (linear, level 0), -2 = hardware LOD (selected
// texture filter), otherwise the authored MMIN selector.
[[maybe_unused]] constexpr char glFragmentShader[]=R"glsl(#version 330 core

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

in vec3 uvq;
in vec4 color;

out vec4 fragmentColor;

void main() {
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
    float q = u_qScale == 0.0 ? uvq.z : gl_FragCoord.w * u_qScale;
    float lod = -log2(abs(q)) * u_lodScale + u_lodK;
    vec2 uv = uvq.xy / uvq.z;
    if (u_glyphBounds.z > 0.0) {
        uv = clamp(uv, u_glyphBounds.xy, u_glyphBounds.zw);
    }
    if (u_clampTopLeft != 0) {
        vec2 extent = vec2(textureSize(u_image, 0));
        uv = clamp(uv, vec2(0.5) / extent, vec2(1.5) / extent);
    }

    vec4 sampleColor;
    if (u_minification == -1) sampleColor = textureLod(u_ui, uv, 0.0);
    else if (u_minification == -2) sampleColor = textureGrad(u_image, uv, dFdx(uv), dFdy(uv));
    else sampleColor = lod <= 0.0 ? textureLod(u_magnified, uv, 0.0) :
        textureLod(u_image, uv, u_minification < 2 ? 0.0 : lod);
    sampleColor.a *= 255.0 / 128.0;

    vec4 result;
    if (u_texturing == 0) result = vec4(color.rgb * (128.0 / 255.0), color.a);
    else if (u_textureFunction == 0) result = sampleColor * color;
    else if (u_textureFunction == 1) result = sampleColor;
    else if (u_textureFunction == 2) result = vec4(sampleColor.rgb * color.rgb + color.a, sampleColor.a + color.a);
    else result = vec4(sampleColor.rgb * color.rgb + color.a, sampleColor.a);

    if (u_alphaTest == 1 && result.a == 0.0) discard;
    if (u_alphaTest == 2 && floor(clamp(result.a * 128.0, 0.0, 255.0)) <= 48.0) discard;
    fragmentColor = result;
}
)glsl";

} // namespace hp2::opengl
