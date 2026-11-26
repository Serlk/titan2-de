#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 ink;
    float time;
    float activity;
    vec2 resolution;
    float treatment;
} ubuf;

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float noise(vec2 p) {
    vec2 cell = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(cell), hash(cell + vec2(1, 0)), f.x),
               mix(hash(cell + vec2(0, 1)), hash(cell + vec2(1, 1)), f.x), f.y);
}
void main() {
    vec2 uv = qt_TexCoord0, p = uv * ubuf.resolution;
    bool rasterMode = ubuf.treatment > .5 && ubuf.treatment < 1.5;
    bool relayMode = ubuf.treatment > 1.5 && ubuf.treatment < 2.5;
    // the quiet styles (studio, paper): only a breath of grain and the event tear
    bool cleanMode = ubuf.treatment > 2.5;
    float edgeDistance = min(min(p.x, ubuf.resolution.x - p.x),
                             min(p.y, ubuf.resolution.y - p.y));
    float edge = 1.0 - smoothstep(2.0, 24.0, edgeDistance);
    // Small-area etched material rather than bright full-screen noise.
    float material = noise(p * .075) * noise(p * .31);
    float flecks = step(.64, material) * hash(floor(p * 1.3));
    float wear = edge * (material * .12 + flecks * .38);
    float scan = step(.72, fract(p.y / 3.0)) * (rasterMode ? .034 : .014);
    float grain = hash(floor(p) + floor(ubuf.time * 9.0)) * .009;
    float sweep = pow(max(0.0, 1.0 - abs(uv.y - fract(ubuf.time * .07)) * 26.0), 2.0) * .018;
    float band = step(.89, hash(vec2(floor(p.y / 5.0), floor(ubuf.time * 30.0))));
    float disruption = ubuf.activity * band * (.05 + .12 * hash(floor(p / 3.0)));
    float a = scan + grain + sweep + disruption;
    if (cleanMode) a = grain * .5 + disruption;
    else if (!rasterMode) a += wear * (relayMode ? .45 : 1.0);
    fragColor = vec4(ubuf.ink.rgb * a, a) * ubuf.qt_Opacity;
}
