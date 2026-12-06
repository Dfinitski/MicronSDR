#version 440
// rgl (rgl.h): a smooth line - the coverage of a pixel by the line (distance to the segment,
// round caps); a line that is not smooth is drawn solid
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vLocal;
layout(location = 2) in vec4 vSeg;
layout(location = 0) out vec4 fragColor;
// flag bits without integer operations (GLSL 1.20 has none)
bool flag(float f, float b) { return mod(floor(f / b + 0.25), 2.0) > 0.5; }
void main()
{
    float f = floor(vSeg.z + 0.5);
    float cov = 1.0;
    if (flag(f, 2.0)) {
        float ex = max(0.0, max(-vLocal.x, vLocal.x - vSeg.x));
        float dist = length(vec2(ex, vLocal.y));
        cov = clamp(vSeg.y + 0.5 - dist, 0.0, 1.0);
        if (cov < 0.004)                    // nothing of the line: no colour and no depth here
            discard;
        if (!flag(f, 1.0)) {                 // no blending: GL draws it without smoothing
            if (cov < 0.5)
                discard;
            cov = 1.0;
        }
    }
    fragColor = vec4(vColor.rgb, vColor.a * cov);
}
