// OpenGL 3.3 core shaders for the Ecstasy OpenGL backend.
//
// The shared native preprocessing (ecstasynative.cpp) already transforms every
// vertex to clip space on the CPU, exactly like the Vulkan backend, so the
// vertex shader is a pass-through. The fragment shader reproduces the Vulkan
// TEX1 default path (textureFunction 0, texturing 1) and the alpha-test gates.

#pragma once

namespace hp2::opengl {

// Pass-through screen/world vertex shader: vertices arrive in clip space.
// Vertex attributes: position(vec4 clip), uvq(vec3), color(vec4 /128 units).
[[maybe_unused]] constexpr char glScreenVertex[] = R"glsl(#version 330 core

layout(location = 0) in vec4 vertexPosition;
layout(location = 1) in vec3 vertexTexture;
layout(location = 2) in vec4 vertexColor;

out vec3 uvq;
out vec4 color;

void main() {
    gl_Position = vertexPosition;
    uvq = vertexTexture;
    color = vertexColor;
}
)glsl";

// Fragment shader: reproduce the Vulkan default TEX1 path.
// u_textureFunction: 0=modulate, 1=plain, 2/3=add
// u_alphaTest: 0=none, 1=reject zero, 2=authored(<=48)
// u_minification: -1=ui linear, -2=grad, 0/1/2=LOD selector
[[maybe_unused]] constexpr char glScreenFragment[] = R"glsl(#version 330 core

uniform sampler2D u_imageTexture;
uniform int u_textureFunction;
uniform int u_alphaTest;
uniform float u_lodScale;
uniform int u_minification;
uniform float u_lodK;

in vec3 uvq;
in vec4 color;

out vec4 fragmentColor;

void main() {
    float q = u_lodScale == 0.0 ? uvq.z : gl_FragCoord.w * u_lodScale;
    float lod = -log2(abs(q)) * u_lodScale + u_lodK;
    vec2 uv = uvq.xy / uvq.z;

    vec4 sampleColor;
    if (u_minification == -1) {
        sampleColor = textureLod(u_imageTexture, uv, 0.0);
    } else {
        sampleColor = lod <= 0.0 ? textureLod(u_imageTexture, uv, 0.0) :
            textureLod(u_imageTexture, uv, u_minification < 2 ? 0.0 : lod);
    }
    sampleColor.a *= 255.0 / 128.0;

    vec4 result;
    if (u_textureFunction == 0) result = sampleColor * color;
    else if (u_textureFunction == 1) result = sampleColor;
    else if (u_textureFunction == 2) result = vec4(sampleColor.rgb * color.rgb + color.a, sampleColor.a + color.a);
    else result = vec4(sampleColor.rgb * color.rgb + color.a, sampleColor.a);

    if (u_alphaTest == 1 && result.a == 0.0) discard;
    if (u_alphaTest == 2 && floor(clamp(result.a * 128.0, 0.0, 255.0)) <= 48.0) discard;

    fragmentColor = result;
}
)glsl";

// Post-process vertex shader: full-screen triangle in clip space [-1,-1]..[3,3].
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

// Post-process fragment shader: simplified pass-through / grayscale / tint.
// u_textureFunction: 9=black and white, 10=destination filter, else pass-through.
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
        float gray = dot(sampleColor.rgb, vec3(0.2126, 0.7152, 0.0722));
        result = vec4(vec3(gray), sampleColor.a);
    } else if (u_textureFunction == 10) {
        result = sampleColor * u_drawParams;
    } else {
        result = sampleColor;
    }

    if (u_drawParams.y == 2.0 && floor(clamp(result.a * 128.0, 0.0, 255.0)) <= 48.0)
        discard;

    fragmentColor = result;
}
)glsl";

} // namespace hp2::opengl