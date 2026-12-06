#version 440
// MicronSDR new panorama: the waterfall. After AetherSDR texturedquad_rowframes.frag (GPL-3):
//  - one ring texture, the newest row at rowOffset; v_uv.y = 0 is the top (the newest row)
//  - every row keeps the frequency range it was made for (frame texture: centre, width) and is
//    remapped into the view - panning and zooming do not destroy the history
//  - smooth scroll: scrollSampleOffsetUnit goes from the new rows' distance to 0 over the row
//    interval (the picture glides instead of jumping a row)
//  - cubic B-spline over 4 rows: the same sharpness at every sub-row phase (no pulsing)
// MicronSDR rows: dataN texels of data, then a strip of noise texels for the areas the row has
// no data for (instead of a flat colour).
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 fragColor;

layout(binding = 1) uniform sampler2D tex;
layout(binding = 2) uniform sampler2D rowFrame;

layout(std140, binding = 0) uniform Uniforms {
    float rowOffset;              // newest row / rows
    float targetCenter;           // view centre - reference centre, Hz
    float targetBandwidth;        // view width, Hz
    float dataFrac;               // data texels / texture width
    float scrollSampleOffsetUnit; // remaining scroll distance / rows
    float texelHeightUnit;        // 1 / rows
    float waterfallRows;          // rows
    float validRows;              // rows written so far
    float texWidth;               // texture width, texels
    float pad1;
    float pad2;
    float pad3;
    vec4 floorColor;
};

vec4 sampleAge(float age, float unit, float rows)
{
    float a = clamp(age, 0.0, rows - 1.0);
    if (a >= validRows)
        return floorColor;
    float rowY = fract(rowOffset + (a + 0.5) * unit);
    vec4 fr = texture(rowFrame, vec2(0.5, rowY));
    if (fr.y <= 0.0)
        return floorColor;
    float srcU = 0.5 + (targetCenter - fr.x) / fr.y + (v_uv.x - 0.5) * targetBandwidth / fr.y;
    if (srcU >= 0.0 && srcU <= 1.0)
        return texture(tex, vec2(srcU * dataFrac, rowY));
    // outside the row's range: its noise strip, at the same texel density
    float dataN = dataFrac * texWidth;
    float stripN = max(texWidth - dataN, 1.0);
    float t = mod(srcU * dataN, stripN);
    return texture(tex, vec2((dataN + t + 0.5) / texWidth, rowY));
}

void main()
{
    if (v_uv.y >= 1.0 - texelHeightUnit) {
        fragColor = floorColor;
        return;
    }
    float unit = max(texelHeightUnit, 0.000001);
    float rows = max(waterfallRows, 1.0);
    float logicalTexel = (v_uv.y + scrollSampleOffsetUnit) / unit - 0.5;
    float base = floor(logicalTexel);
    float f = fract(logicalTexel);
    float f2 = f * f;
    float f3 = f2 * f;
    float w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
    float w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    float w2 = (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0;
    float w3 = f3 / 6.0;
    fragColor = sampleAge(base - 1.0, unit, rows) * w0
              + sampleAge(base,       unit, rows) * w1
              + sampleAge(base + 1.0, unit, rows) * w2
              + sampleAge(base + 2.0, unit, rows) * w3;
}
