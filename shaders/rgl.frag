#version 440
// rgl (rgl.h): GL_MODULATE - the texture (a white texel for untextured draws) times the colour
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
layout(binding = 0) uniform sampler2D tex;
void main()
{
    fragColor = texture(tex, vUv) * vColor;
}
