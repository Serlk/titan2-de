#version 440
// What the shade leaves of the screen behind it: darkened, lined like a monitor, with a dim
// band rolling down and a little static.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 bg;
    vec4 ink;
    float time;
    vec2 resolution;
} ubuf;

float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }

void main() {
    vec2 px = qt_TexCoord0 * ubuf.resolution;
    float line = step(0.5, fract(px.y / 3.0));
    float y = fract(qt_TexCoord0.y - ubuf.time * 0.12);
    float roll = exp(-pow((y - 0.5) * 10.0, 2.0));
    float grain = hash(floor(px / 2.0) + floor(ubuf.time * 24.0)) * 0.05;
    float a = 0.86 - 0.10 * line;
    vec3 c = ubuf.bg.rgb * (0.85 + 0.15 * line) + ubuf.ink.rgb * (0.06 * roll + grain * 0.4);
    fragColor = vec4(c * a, a) * ubuf.qt_Opacity;
}
