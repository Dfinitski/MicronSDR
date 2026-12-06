#version 440
// MicronSDR new panorama: the overlay picture, premultiplied alpha (AetherSDR overlay.frag, GPL-3)
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 fragColor;
layout(binding = 1) uniform sampler2D tex;
void main()
{
    fragColor = texture(tex, v_uv);
}
