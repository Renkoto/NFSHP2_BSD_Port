// OpenGL 3.3 core shaders for the Ecstasy OpenGL backend.
// Adapted from the Vulkan GLSL 450 sources in ecstasye.cpp.
// GL 3.3 adaptations:
//   - #version 330 core instead of #version 450
//   - No SSBO: frame data passed as uniforms where needed
//   - No push constants: plain uniforms
//   - No layout(constant_id): #define specializations
//   - gl_InstanceIndex -> gl_InstanceID, gl_VertexIndex -> gl_VertexID
//   - depth range: [-1,1] (no glClipControl in GL 3.3 core)

#pragma once

namespace hp2::opengl {

// Simple screen polygon shader: textured quad for UI/menu rendering.
// Vertex attributes: position(vec4), uvq(vec3), color(vec4)
[[maybe_unused]] constexpr char glScreenVertex[] = R"glsl(#version 330 core

layout(location = 0) in vec4 vertexPosition;
layout(location = 1) in vec3 vertexTexture;
layout(location = 2) in vec4 vertexColor;

uniform mat4 u_modelToClip;
uniform vec4 u_clipMapping;

out vec3 uvq;
out vec4 color;

void main() {
    vec4 p = vertexPosition;
    vec4 projected = u_modelToClip * p;
    projected.z = (projected.z + projected.w) * 0.5;
    projected.xy = projected.xy * u_clipMapping.xy + projected.w * u_clipMapping.zw;
    gl_Position = projected;
    uvq = vertexTexture;
    color = vertexColor;
}
)glsl";

// Fragment shader for screen polygons: sample texture, multiply by color,
// optional alpha test.
[[maybe_unused]] constexpr char glScreenFragment[] = R"glsl(#version 330 core

#define MATERIAL_TEXTURING 1
#define MATERIAL_ALPHA_TEST 0

uniform sampler2D u_imageTexture;
uniform vec4 u_drawParams;  // x=lodScale, y=alphaTest, z=minification, w=unused

in vec3 uvq;
in vec4 color;

out vec4 fragmentColor;

void main() {
    float q = uvq.z;
    float uvz = q != 0.0 ? 1.0 / q : 1.0;
    float lod = -log2(abs(q)) * u_drawParams.x;
    vec2 uv = uvq.xy * uvz;

    vec4 sampleColor;
    if (u_drawParams.z < 0.0) {
        sampleColor = textureLod(u_imageTexture, uv, 0.0);
    } else {
        sampleColor = lod <= 0.0 ? textureLod(u_imageTexture, uv, 0.0) :
            textureLod(u_imageTexture, uv, u_drawParams.z < 2.0 ? 0.0 : lod);
    }
    sampleColor.a *= 255.0 / 128.0;

    vec4 result;
#if MATERIAL_TEXTURING == 0
    result = vec4(color.rgb * (128.0 / 255.0), color.a);
#else
    result = sampleColor * color;
#endif

#if MATERIAL_ALPHA_TEST == 1
    if (result.a == 0.0) discard;
#endif
    if (u_drawParams.y == 2.0 && floor(clamp(result.a * 128.0, 0.0, 255.0)) <= 48.0) discard;

    fragmentColor = result;
}
)glsl";

// Post-process vertex shader: renders a full-screen triangle
// covering [-1,-1] to [3,3] in clip space.
// Used by FogPass, FocusMaskPass, DepthOfFieldPass, BlackAndWhitePass,
// DestinationFilterPass.
[[maybe_unused]] constexpr char glPostProcessVertex[] = R"glsl(#version 330 core

layout(location = 0) in vec4 vertexPosition;
layout(location = 1) in vec3 vertexTexture;

uniform vec4 u_clipMapping;

out vec3 uvq;

void main() {
    vec4 p = vertexPosition;
    p.xy = p.xy * u_clipMapping.xy + p.w * u_clipMapping.zw;
    gl_Position = p;
    uvq = vertexTexture;
}
)glsl";

// Post-process fragment shader: samples a texture and applies a
// texture-function-specific effect.
// u_textureFunction: 5=fog, 6=focus mask, 8=depth of field,
//                    9=black and white, 10=destination filter
// u_lodScale: LOD scale for texture sampling
// u_drawParams: x=lodScale, y=alphaTest, z=minification, w=unused
[[maybe_unused]] constexpr char glPostProcessFragment[] = R"glsl(#version 330 core

uniform sampler2D u_imageTexture;
uniform int u_textureFunction;
uniform vec4 u_drawParams;

in vec3 uvq;

out vec4 fragmentColor;

void main() {
    float q = uvq.z;
    float uvz = q != 0.0 ? 1.0 / q : 1.0;
    vec2 uv = uvq.xy * uvz;

    vec4 sampleColor = texture(u_imageTexture, uv);
    sampleColor.a *= 255.0 / 128.0;

    vec4 result;
    if (u_textureFunction == 9) {
        // BlackAndWhite: luminance to grayscale
        float gray = dot(sampleColor.rgb, vec3(0.2126, 0.7152, 0.0722));
        result = vec4(vec3(gray), sampleColor.a);
    } else if (u_textureFunction == 10) {
        // DestinationFilter: modulate by drawParams tint
        result = sampleColor * u_drawParams;
    } else {
        // Fog/FocusMask/DepthOfField: pass through (simplified)
        result = sampleColor;
    }

    if (u_drawParams.y == 2.0 && floor(clamp(result.a * 128.0, 0.0, 255.0)) <= 48.0)
        discard;

    fragmentColor = result;
}
)glsl";

} // namespace hp2::opengl
