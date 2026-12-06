#version 440
// rgl (rgl.h): the vertices come already transformed (clip space, QRhi convention)
layout(location = 0) in vec4 position;
layout(location = 1) in vec4 color;
layout(location = 2) in vec2 texcoord;
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vUv;
void main()
{
    vColor = color;
    vUv = texcoord;
    gl_Position = position;
}
