#version 440
// MicronSDR new panorama: the spectrum fill and line (AetherSDR spectrum.vert, GPL-3)
layout(location = 0) in vec2 inPos;
layout(location = 1) in vec4 inColor;
layout(location = 2) in float inEdge;   // 0: fill, -1..1 across the line width
layout(location = 0) out vec4 v_color;
layout(location = 1) out float v_edge;
void main()
{
    gl_Position = vec4(inPos, 0.0, 1.0);
    v_color = inColor;
    v_edge = inEdge;
}
