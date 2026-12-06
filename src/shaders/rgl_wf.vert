#version 440
// MicronSDR panorama: the waterfall quad in the rgl frame (WfRhi) - clip space positions
// (QRhi convention, with the depth of the old waterfall quads); the fragment shader is
// pan_wf.frag (after AetherSDR texturedquad_rowframes.frag, GPL-3)
layout(location = 0) in vec4 position;
layout(location = 1) in vec2 texcoord;
layout(location = 0) out vec2 v_uv;
void main()
{
    gl_Position = position;
    v_uv = texcoord;
}
