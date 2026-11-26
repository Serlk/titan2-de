#version 440
// Signal acquisition for transitions. A scan beam sweeps down: above it the picture is
// locked, at its front it resolves through an ordered dither, below it nothing yet; the beam
// itself is a hot accent line with a soft halo. While the signal settles, bands tear
// sideways, the RGB channels split, blocks drop into the accent and scanlines darken.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 ink;
    float amount;      // 0 clean … 1 fully torn
    float reveal;      // beam position: 0 top … 1 past the bottom (all shown)
    float time;
    vec2 resolution;
    float soft;        // 1: a plain fade by reveal (calm, night ops) — no tearing, no beam
} ubuf;
layout(binding = 1) uniform sampler2D source;

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
// ordered dither threshold, arithmetic only (GLSL ES 1.00 has no array constructors)
float bayer2(vec2 a) { a = floor(a); return fract(dot(a, vec2(0.5, a.y * 0.75))); }
float bayer4(vec2 a) { return bayer2(0.5 * a) * 0.25 + bayer2(a) + 0.03; }

void main() {
    vec2 uv = qt_TexCoord0;
    if (ubuf.soft > 0.5) {
        fragColor = texture(source, uv) * ubuf.reveal * ubuf.qt_Opacity;
        return;
    }
    vec2 px = uv * ubuf.resolution;
    float tick = floor(ubuf.time * 30.0);
    // torn bands of uneven height, re-cut every frame
    float coarse = floor(px.y / 18.0);
    float band = floor(px.y / mix(2.0, 22.0, hash(vec2(coarse, tick))));
    float torn = step(1.0 - ubuf.amount * 0.8, hash(vec2(band, tick)));
    float shift = (hash(vec2(band, tick + 7.0)) - 0.5) * 0.14 * ubuf.amount * torn;
    float split = 0.012 * ubuf.amount + 0.004 * torn;
    vec2 at = vec2(uv.x + shift, uv.y);
    vec4 g = texture(source, at);
    vec4 rs = texture(source, at + vec2(split, 0.0));
    vec4 bs = texture(source, at - vec2(split, 0.0));
    vec4 color = vec4(rs.r, g.g, bs.b, max(g.a, max(rs.a, bs.a)));
    // dropped blocks flash the accent
    vec2 block = floor(px / vec2(56.0, 9.0));
    float drop = step(1.0 - ubuf.amount * 0.10, hash(block + tick));
    color.rgb = mix(color.rgb, ubuf.ink.rgb, drop * 0.75);
    color.a = max(color.a, drop * 0.75 * ubuf.amount);
    // scanlines and a flicker of the whole frame while unsettled
    color.rgb *= 1.0 - step(0.66, fract(px.y / 3.0)) * 0.4 * ubuf.amount;
    color.rgb *= 1.0 + (hash(vec2(tick, 3.0)) - 0.5) * 0.35 * ubuf.amount;
    // the beam: locked above, dithered at the front, dark below
    float front = ubuf.reveal * (ubuf.resolution.y + 40.0) - 20.0;
    float d = front - px.y;                                  // > 0: above the front
    float shown = d > 18.0 ? 1.0 : (d < 0.0 ? 0.0 : step(bayer4(px), d / 18.0));
    float beam = (ubuf.reveal < 1.0) ? exp(-abs(d) / 1.5) + 0.35 * exp(-abs(d) / 14.0) : 0.0;
    vec3 hot = mix(ubuf.ink.rgb, vec3(1.0), 0.55);
    color = color * shown;
    color.rgb += hot * beam;
    color.a = max(color.a, min(1.0, beam));
    fragColor = color * ubuf.qt_Opacity;
}
