#version 440
// rgl (rgl.h): a line segment - one instance per segment, six corners make a quad around it.
// Flags (w0.y): 1 blending, 2 smooth (GL_LINE_SMOOTH: a quad of the width + 1 px, round caps,
// the coverage in the fragment shader), 4 round point (a segment of length 0), 8 on the pixel
// grid (horizontal / vertical GL_LINES: sharp 1 px). Not smooth: a parallelogram of the line
// width along the minor axis, drawn solid - the aliased GL line (one pixel per column / row).
layout(location = 0) in vec2 corner;        // x: 0 start .. 1 end, y: -1 .. 1 across
layout(location = 1) in vec4 p0;            // the end points, clip space (QRhi convention)
layout(location = 2) in vec4 c0;
layout(location = 3) in vec2 w0;            // half width (px), flags
layout(location = 4) in vec4 p1;
layout(location = 5) in vec4 c1;
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vLocal;       // along the segment from p0, across (px)
layout(location = 2) out vec4 vSeg;         // segment length, half width (px), flags
layout(std140, binding = 0) uniform buf {
    vec4 vp;                                // render target size, pixels
};
// flag bits without integer operations (GLSL 1.20 has none)
bool flag(float f, float b) { return mod(floor(f / b + 0.25), 2.0) > 0.5; }
void main()
{
    vec2 hs = vp.xy * 0.5;
    vec2 a = (p0.xy / p0.w + 1.0) * hs;
    vec2 b = (p1.xy / p1.w + 1.0) * hs;
    float hw = w0.x;
    float f = floor(w0.y + 0.5);
    bool smoothL = flag(f, 2.0);
    bool isPoint = flag(f, 4.0);
    if (flag(f, 8.0)) {
        float wpx = max(1.0, floor(2.0 * hw + 0.5));
        bool odd = mod(wpx, 2.0) > 0.5;
        if (abs(a.y - b.y) < 1e-3) {
            float y = odd ? floor(a.y) + 0.5 : floor(a.y + 0.5);
            a.y = y; b.y = y;
        } else if (abs(a.x - b.x) < 1e-3) {
            float x = odd ? floor(a.x) + 0.5 : floor(a.x + 0.5);
            a.x = x; b.x = x;
        }
    }
    vec2 d = b - a;
    float L = length(d);
    vec2 u = (L > 1e-4) ? d / L : vec2(1.0, 0.0);
    vec2 n = vec2(-u.y, u.x);
    if (!smoothL)                           // GL: the width along the minor axis (one pixel per
        n = (abs(d.x) >= abs(d.y)) ? vec2(0.0, 1.0) : vec2(1.0, 0.0);   // column / row)
    float eAlong = smoothL ? hw + 1.0 : 0.0;
    float eAcross = smoothL ? hw + 1.0 : hw;
    if (L <= 1e-4 && !isPoint)                // a segment of length 0 draws nothing (as GL)
        eAlong = eAcross = 0.0;
    float t = mix(-eAlong, L + eAlong, corner.x);
    float s = corner.y * eAcross;
    vec2 P = a + u * t + n * s;
    float k = (L > 1e-4) ? clamp(t / L, 0.0, 1.0) : 0.0;
    float z = mix(p0.z / p0.w, p1.z / p1.w, k);
    gl_Position = vec4(P / hs - 1.0, z, 1.0);
    vColor = mix(c0, c1, k);
    vLocal = vec2(t, s);
    vSeg = vec4(L, hw, f, 0.0);
}
